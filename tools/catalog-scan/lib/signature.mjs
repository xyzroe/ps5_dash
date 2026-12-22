// SPDX-License-Identifier: GPL-3.0-or-later
// Build signature entries (PLAN §6 schema 1) from scan summaries + manual overrides.

import { pmSlug } from './normalize.mjs';
import { confAtLeast } from './confidence.mjs';
import { pickTitles, pickProcess, escRe } from './fingerprint.mjs';

export const SCHEMA_VERSION = 1;
// Process names seen in the S1 process list on a real PS5 12.60 (docs/probe-12.60.json); minire patterns (case-insensitive,
// no alternation). They add one point to the score (src/core/svcprobe.c), never identify a service on their own.
export const PROCESS_BY_ID = {
  transmission: '^transmission', 'leonida-ee': '^leonida', 'home-screen-manager': '^homescreenmanager',
  pldmgr: '^pldmgr', 'ps5-web-file-manager': '^web-file-mgr', elfldr: '^elfldr',
};
const QUIET_PORTS = new Set([9020, 9021, 3232, 9081, 9090, 47991]);

export function urlFor(kind, port, path = '/') {
  if (kind === 'http') return `http://{host}:${port}${path}`;
  if (kind === 'ftp') return `ftp://{host}:${port}/`;
  return null; // ssh/telnet/tcp: opened by a client, UI shows a hint
}

/** Title regex: the plain-ASCII beginning (the console sees raw HTML, so entities and dashes are cut off). */
export function titleRe(title) {
  const a = String(title).split(/[^\x20-\x7e]|[&<>"']/)[0].trim().slice(0, 48);
  return a.length >= 4 ? `^${escRe(a)}` : null;
}

/** What the sources say about the pages and the process: {titles, title_strong, process}. */
export function fingerprint(rec, { titles = [], procs = [] } = {}) {
  const picked = pickTitles(titles, rec);
  const res = [...new Set(picked.map((t) => titleRe(t.title)).filter(Boolean))];
  return { process: pickProcess(procs, rec), ...(res.length ? { titles: res, title_strong: picked.some((t) => t.own) } : {}) };
}

/** Auto signature from a scanned record (cls === 'service'). */
export function autoSignature(rec, summary, minConf = 'medium', fp = {}) {
  const ports = summary.ports.filter((p) => confAtLeast(p.confidence, minConf)).slice(0, 3);
  const main = ports.find((p) => p.kind === 'http') || ports[0];
  const conf = ports.map((p) => p.confidence).includes('high') && main.confidence === 'high' ? 'high' : main.confidence;
  return {
    id: pmSlug(rec.name) || rec.titleid.toLowerCase(),
    name: { en: rec.name },
    icon: pmSlug(rec.name),
    titleid: rec.titleid || null,
    ports: ports.map((p) => ({ port: p.port, proto: p.proto, ...(QUIET_PORTS.has(p.port) ? { quiet: true } : {}) })),
    url: urlFor(main.kind, main.port),
    kind: main.kind,
    quiet: QUIET_PORTS.has(main.port),
    match: { process: null, http: main.kind === 'http' ? { path: '/', status: null, strong: false } : null,
      banner: main.kind === 'ftp' ? '^220' : null, version: null, ...fingerprint(rec, fp) },
    pm_id: rec.pm_id || null,
    confidence: conf,
    verified: false,
    source: rec.source_repo || rec.artifact_url || null,
    sources: rec.sources,
    version: rec.version || null,
  };
}

/** Apply a manual/LLM override: {drop}, or fields to merge (deep for match). */
export function applyOverride(sig, ov, rec, fp = {}) {
  if (!ov) return sig;
  if (ov.drop) return null;
  const base = sig || autoSignature(rec, { ports: (ov.ports || []).map((p) => ({ ...p, kind: ov.kind || 'http', confidence: ov.confidence || 'medium' })) }, 'low', fp);
  const out = { ...base, ...ov, match: { ...base.match, ...(ov.match || {}) } };
  if ((ov.ports || ov.kind || ov.path) && ov.url === undefined) out.url = urlFor(out.kind, (ov.ports || out.ports)[0].port, ov.path || '/');
  if (ov.kind === 'http' && !out.match.http) out.match.http = { path: ov.path || '/', status: null, strong: false };
  if (ov.ports) out.ports = ov.ports.map((p) => ({ proto: 'tcp', ...p }));
  if (out.match.http && out.kind !== 'http') out.match.http = null;
  delete out.path; delete out.drop;
  out.reviewed = true;
  return out;
}

/**
 * Compact form for the ELF: no evidence/notes, no null fields. Low-confidence entries are included: the matcher
 * (src/core/svcprobe.c) calls a service recognised only with evidence (title, header, banner, process), a port
 * number alone gives "maybe" at most, whatever the confidence of the signature.
 */
export function compact(src) {
  const clean = (v) => {
    if (Array.isArray(v)) return v.map(clean);
    if (v && typeof v === 'object') return Object.fromEntries(Object.entries(v).filter(([k, x]) => x !== null && (x !== false || k === 'verified')).map(([k, x]) => [k, clean(x)]));
    return v;
  };
  const sigs = src.signatures.map(({ evidence, note, sources, reviewed, title_evidence, aliases, version, ...rest }) => clean(rest));
  return { schema_version: src.schema_version, generated: src.generated, sources: src.sources, signatures: sigs };
}

/** Forks: same main port and a common title = one service. The first entry in `sigs` order wins, others become aliases. */
export function mergeForks(sigs, rank = () => 0) {
  const order = [...sigs].sort((a, b) => rank(b) - rank(a));
  const by = new Map(); const gone = new Set();
  for (const s of order) {
    const port = s.ports[0].port;
    const ts = (s.match?.titles || []).map((t) => t.toLowerCase());
    const first = (by.get(port) || []).find((f) => f.ts.some((a) => ts.some((b) => a.startsWith(b) || b.startsWith(a))));
    if (first) { gone.add(s); (first.s.aliases ||= []).push(s.source || s.id); continue; }
    by.set(port, [...(by.get(port) || []), { s, ts }]);
  }
  const left = sigs.filter((s) => !gone.has(s));
  // a title claimed by several services (different ports) does not identify any of them on its own
  const cnt = new Map();
  for (const s of left) for (const t of new Set(s.match?.titles || [])) cnt.set(t.toLowerCase(), (cnt.get(t.toLowerCase()) || 0) + 1);
  for (const s of left) if (s.match?.title_strong && s.match.titles.some((t) => cnt.get(t.toLowerCase()) > 1)) s.match.title_strong = false;
  return left;
}

/** What the matcher can prove for this signature: 'title' | 'header' | 'banner' | 'process' | 'quiet' | null (port only). */
export function proof(s) {
  const m = s.match || {};
  if (s.quiet) return 'quiet';
  if (m.titles?.length || m.http?.title) return 'title';
  if (m.http?.headers || m.http?.server || m.http?.body) return 'header';
  if (m.banner) return 'banner';
  return m.process ? 'process' : null;
}

const REQ = ['id', 'name', 'ports', 'kind', 'match', 'confidence', 'verified'];
export function validate(doc) {
  const errs = [];
  if (doc.schema_version !== SCHEMA_VERSION) errs.push('schema_version');
  const ids = new Set();
  for (const s of doc.signatures || []) {
    for (const k of REQ) if (s[k] === undefined) errs.push(`${s.id}: missing ${k}`);
    if (ids.has(s.id)) errs.push(`${s.id}: duplicate id`);
    ids.add(s.id);
    if (!/^[a-z0-9][a-z0-9._-]*$/.test(s.id || '')) errs.push(`${s.id}: bad id`);
    if (!['low', 'medium', 'high'].includes(s.confidence)) errs.push(`${s.id}: confidence`);
    for (const p of s.ports || []) if (!(p.port >= 1 && p.port <= 65535) || !['tcp', 'udp'].includes(p.proto)) errs.push(`${s.id}: port ${p.port}`);
    if (!s.ports?.length) errs.push(`${s.id}: no ports`);
    if (s.url && !/^(https?|ftp):\/\/\{host\}:\d+/.test(s.url)) errs.push(`${s.id}: url`);
    if (s.ports?.some((p) => p.port === 10000)) errs.push(`${s.id}: uses 10000 (ps5-dash)`);
  }
  return errs;
}
