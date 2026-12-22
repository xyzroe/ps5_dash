// SPDX-License-Identifier: GPL-3.0-or-later
// Stages A-E glue. Pure where possible so tests can drive it with the mock source.

import { normalizeRecord, dedup, prefilter } from './normalize.mjs';
import { summarize } from './confidence.mjs';
import { autoSignature, applyOverride, PROCESS_BY_ID, SCHEMA_VERSION, validate, mergeForks, urlFor } from './signature.mjs';
import { makeShards, shardKey } from './shards.mjs';
import { scanKey } from './cache.mjs';

/** A: lists = [{source, items}] in priority order. */
export function ingest(lists) {
  const all = [];
  for (const { source, items } of lists) for (const it of items) all.push(normalizeRecord(it, source));
  const recs = dedup(all);
  for (const r of recs) r.prefilter = prefilter(r);
  return recs;
}

// Services whose own port is in FOREIGN_PORTS (they ARE the well-known service).
const OWN_PORTS = { ftpsrv: [2121], klogsrv: [3232], etahen: [1337, 9090, 9081, 12800], onionhen: [1337, 9090, 9081, 12800], pldmgr: [8084], 'ps5-payload-manager': [8084], shadowmountplus: [10101] };
const isLoader = (r) => /elfldr|elf ?loader/i.test(`${r.name} ${r.repo || ''}`);

/**
 * B: scan kept records. scanner(rec) -> { rows, hasServerApi, fromArtifact, ref, error }.
 * Results cached by titleid+version+sha256.
 */
export async function scanRecords(recs, { scanner, cache, concurrency = 4, log = () => {} }) {
  const todo = recs.filter((r) => r.prefilter.keep);
  const results = [];
  let next = 0; let done = 0;
  async function worker() {
    while (next < todo.length) {
      const rec = todo[next++];
      const key = scanKey(rec);
      let res = cache?.get(key);
      if (!res) {
        try { res = await scanner(rec); } catch (e) { res = { rows: [], error: String(e.message || e) }; }
        if (!res.error) cache?.set(key, res);
      }
      const rows = [...(res.rows || [])];
      // hand-kept list (ps5elfs): counts as documentation of the port
      (rec.extra?.known_ports || []).slice(0, 2).forEach((port) => rows.push({ port, proto: 'tcp', svc: 'http', file: 'PS5-elfs/known_payloads.json:1', snippet: `${rec.name}: ${port}`, rule: 'known-list', strength: 2, where: 'readme', server_file: false }));
      const summary = summarize(rows, { hasServerApi: res.hasServerApi, isLoader: isLoader(rec), isDns: /dns/i.test(rec.name), ownPorts: OWN_PORTS[rec.pm_id] || [], fromArtifact: res.fromArtifact });
      results.push({ rec, rows, titles: res.titles || [], procs: res.procs || [], summary, meta: { ref: res.ref, error: res.error, fromArtifact: !!res.fromArtifact, serverFiles: res.serverFiles } });
      done++;
      if (done % 10 === 0 || done === todo.length) log(`scanned ${done}/${todo.length}`);
    }
  }
  await Promise.all(Array.from({ length: Math.min(concurrency, todo.length || 1) }, worker));
  results.sort((a, b) => todo.indexOf(a.rec) - todo.indexOf(b.rec));
  return results;
}

/** evidence.jsonl rows: {titleid, version, port, proto, file, snippet, rule, confidence}. */
export function evidenceRows(results) {
  const out = [];
  for (const { rec, rows, summary } of results) {
    const conf = new Map(summary.ports.map((p) => [p.port, p.confidence]));
    for (const r of rows) {
      if (!conf.has(r.port)) continue;
      out.push({ titleid: rec.titleid, pm_id: rec.pm_id || null, version: rec.version, port: r.port, proto: r.proto,
        file: r.file, snippet: r.snippet, rule: r.rule, confidence: conf.get(r.port) });
    }
  }
  return out;
}

export function ambiguous(results, overrides = {}) {
  return results.filter((x) => x.summary.cls === 'ambiguous' && !overrides[shardKey(x.rec)]);
}

export function shards(results, overrides) { return makeShards(ambiguous(results, overrides)); }

/** E/build: signatures.src.json document. */
export function build(results, { overrides = {}, extra = [], sources = [], generated = new Date().toISOString() } = {}) {
  const sigs = [];
  for (const x of results) {
    const key = shardKey(x.rec);
    const ov = overrides[key];
    let sig = x.summary.cls === 'service' ? autoSignature(x.rec, x.summary, 'medium', x) : null;
    if (ov) sig = applyOverride(sig, ov, x.rec, x);
    if (!sig) continue;
    if (sig.kind === 'tcp' && sig.match.titles?.length && !sig.quiet) {   // it serves pages: the guess "tcp" was too careful
      sig.kind = 'http'; sig.url = urlFor('http', sig.ports[0].port); sig.match.http = { path: '/' };
    }
    const ports = new Set(sig.ports.map((p) => p.port));
    sig.evidence = evidenceRows([x]).filter((e) => ports.has(e.port)).slice(0, 12)
      .map(({ file, snippet, rule, confidence, port }) => ({ port, file, snippet, rule, confidence }));
    const tf = (x.titles || []).filter((t) => (sig.match.titles || []).some((r) => new RegExp(r, 'i').test(t.title)));
    if (tf.length) sig.title_evidence = tf.slice(0, 3);
    if (ov?.note) sig.note = ov.note;
    sigs.push(sig);
  }
  for (const s of extra) sigs.push({ verified: false, ...s, reviewed: true });
  // stores and Payload Manager before a GitHub search hit; reviewed and verified first
  const rank = (s) => (s.verified ? 8 : 0) + (s.pm_id ? 4 : 0) + (s.reviewed ? 2 : 0) + ((s.sources || []).some((x) => x !== 'github') ? 1 : 0);
  const kept = mergeForks(sigs, rank);
  sigs.length = 0; sigs.push(...kept);
  // unique ids
  const seen = new Map();
  for (const s of sigs) {
    const n = seen.get(s.id) || 0;
    seen.set(s.id, n + 1);
    if (n) s.id = `${s.id}-${(s.titleid || String(n + 1)).toLowerCase()}`;
  }
  for (const s of sigs) if (s.match && !s.match.process && PROCESS_BY_ID[s.id]) s.match.process = PROCESS_BY_ID[s.id];
  sigs.sort((a, b) => a.id.localeCompare(b.id));
  const doc = { schema_version: SCHEMA_VERSION, generated, sources, signatures: sigs };
  const errs = validate(doc);
  if (errs.length) throw new Error(`invalid signatures: ${errs.join('; ')}`);
  return doc;
}
