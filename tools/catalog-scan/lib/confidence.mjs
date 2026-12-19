// SPDX-License-Identifier: GPL-3.0-or-later
// Confidence rules (PLAN §3.7 B): README + code = high; code in a server file = medium;
// README only = medium; strings / weak hints = low. Artifact (binary) evidence is capped at medium.

import { LOADER_PORTS } from './rules.mjs';

// Ports of OTHER well-known PS5 services that READMEs tell users to use (upload via ftpsrv 2121,
// etaHEN FTP 1337 / WebUI 12800, klog 3232, Payload Manager 8084, ...). Low ports (<1024) are mostly
// outbound (53 DNS, 80/443) or noise. Both count only with a hard server definition in code.
export const FOREIGN_PORTS = new Set([2121, 2120, 1337, 3232, 9081, 9090, 12800, 8084, 10101, 9028, 19113]);
const hard = (r) => r.where === 'code' && r.server_file && r.strength >= 3;
export function admissible(r, own = false) {
  if (own) return true;
  if (r.port === 53 || r.port === 80 || r.port === 443) return false; // outbound DNS/HTTP(S)
  if (r.port < 1024 || FOREIGN_PORTS.has(r.port)) return hard(r);
  return true;
}

const RANK = { low: 0, medium: 1, high: 2 };
export const maxConf = (a, b) => (RANK[a] >= RANK[b] ? a : b);
export const confAtLeast = (c, min) => RANK[c] >= RANK[min];

/** Confidence of one port given all its evidence rows. */
export function portConfidence(rows) {
  const codeServer = rows.some((r) => r.where === 'code' && r.server_file && r.strength >= 2);
  const codeAny = rows.some((r) => r.where === 'code' && r.strength >= 2);
  const readme = rows.some((r) => r.where === 'readme' && r.strength >= 2);
  const readmeWeak = rows.some((r) => r.where === 'readme');
  const strings = rows.some((r) => r.where === 'strings');
  const files = new Set(rows.map((r) => r.file.split(':')[0])).size;
  let c = 'low';
  if ((codeServer || codeAny) && (readme || readmeWeak)) c = 'high';
  else if (codeServer && files >= 2) c = 'high';
  else if (codeServer || readme) c = 'medium';
  else if (codeAny && files >= 2) c = 'medium';
  if (strings && !codeAny && !readmeWeak) c = rows.filter((r) => r.where === 'strings').length >= 2 ? 'medium' : 'low';
  return c;
}

/**
 * Summarise a record's evidence: ports with confidence and a class.
 * class: 'service' (port >= medium), 'ambiguous' (needs stage C), 'none' (dropped).
 */
export function summarize(rows, { hasServerApi = false, isLoader = false, fromArtifact = false, ownPorts = [], isDns = false } = {}) {
  const byPort = new Map();
  for (const r of rows) {
    if (LOADER_PORTS.has(r.port) && !isLoader) continue;
    if (!admissible(r, ownPorts.includes(r.port) || (isLoader && LOADER_PORTS.has(r.port)) || (r.port === 53 && isDns))) continue;
    if (!byPort.has(r.port)) byPort.set(r.port, []);
    byPort.get(r.port).push(r);
  }
  const ports = [];
  for (const [port, prs] of byPort) {
    let confidence = portConfidence(prs);
    if (fromArtifact && confidence === 'high') confidence = 'medium';
    const kinds = {};
    for (const r of prs) kinds[r.svc] = (kinds[r.svc] || 0) + r.strength;
    const svc = Object.entries(kinds).sort((a, b) => b[1] - a[1] || (a[0] === 'tcp') - (b[0] === 'tcp'))[0][0];
    ports.push({ port, proto: prs.find((r) => r.svc === svc)?.proto || 'tcp', kind: svc, confidence, hits: prs.length });
  }
  ports.sort((a, b) => RANK[b.confidence] - RANK[a.confidence] || b.hits - a.hits || a.port - b.port);
  const strong = ports.filter((p) => confAtLeast(p.confidence, 'medium'));
  let cls = 'none';
  const reasons = [];
  if (strong.length && strong.length <= 3 && (hasServerApi || fromArtifact || strong.some((p) => p.confidence === 'high'))) cls = 'service';
  else if (strong.length > 3) { cls = 'ambiguous'; reasons.push('many-ports'); }
  else if (strong.length && !hasServerApi) { cls = 'ambiguous'; reasons.push('port-without-server-api'); }
  else if (hasServerApi && ports.length) { cls = 'ambiguous'; reasons.push('weak-ports-only'); }
  else if (hasServerApi) { cls = 'ambiguous'; reasons.push('server-api-no-port'); }
  else if (ports.length) { cls = 'ambiguous'; reasons.push('weak-ports-no-server'); }
  return { cls, reasons, ports };
}
