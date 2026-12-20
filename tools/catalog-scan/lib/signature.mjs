// SPDX-License-Identifier: GPL-3.0-or-later
// Build signature entries (PLAN §6 schema 1) from scan summaries + manual overrides.

import { pmSlug } from './normalize.mjs';
import { confAtLeast } from './confidence.mjs';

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

/** Auto signature from a scanned record (cls === 'service'). */
export function autoSignature(rec, summary, minConf = 'medium') {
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
      banner: main.kind === 'ftp' ? '^220' : null, version: null },
    pm_id: rec.pm_id || null,
    confidence: conf,
    verified: false,
    source: rec.source_repo || rec.artifact_url || null,
    sources: rec.sources,
    version: rec.version || null,
  };
}

/** Apply a manual/LLM override: {drop}, or fields to merge (deep for match). */
export function applyOverride(sig, ov, rec) {
  if (!ov) return sig;
  if (ov.drop) return null;
  const base = sig || autoSignature(rec, { ports: (ov.ports || []).map((p) => ({ ...p, kind: ov.kind || 'http', confidence: ov.confidence || 'medium' })) }, 'low');
  const out = { ...base, ...ov, match: { ...base.match, ...(ov.match || {}) } };
  if ((ov.ports || ov.kind || ov.path) && ov.url === undefined) out.url = urlFor(out.kind, (ov.ports || out.ports)[0].port, ov.path || '/');
  if (ov.kind === 'http' && !out.match.http) out.match.http = { path: ov.path || '/', status: null, strong: false };
  if (ov.ports) out.ports = ov.ports.map((p) => ({ proto: 'tcp', ...p }));
  if (out.match.http && out.kind !== 'http') out.match.http = null;
  delete out.path; delete out.drop;
  out.reviewed = true;
  return out;
}

/** Compact form for the ELF: no evidence/notes, no low-confidence entries. */
export function compact(src) {
  const sigs = src.signatures.filter((s) => s.confidence !== 'low').map((s) => {
    const { evidence, note, sources, reviewed, ...rest } = s;
    return rest;
  });
  return { schema_version: src.schema_version, generated: src.generated, sources: src.sources, signatures: sigs };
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
