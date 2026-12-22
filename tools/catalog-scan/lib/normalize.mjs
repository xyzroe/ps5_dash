// SPDX-License-Identifier: GPL-3.0-or-later
// Stage A helpers: normalisation, dedup, PM slug, network-service prefilter.

export const RECORD_FIELDS = ['titleid', 'name', 'kind', 'category', 'description', 'version',
  'source_repo', 'artifact_url', 'sha256', 'icon_url'];

/** Same algorithm as ps5-payload-manager src/repository.c slot_slug(). */
export function pmSlug(input) {
  let out = '';
  let lastDash = true;
  for (const ch of String(input || '')) {
    if (/^[A-Za-z0-9]$/.test(ch)) { out += ch.toLowerCase(); lastDash = false; }
    else if ((ch === '.' || ch === '_') && out.length > 0 && !out.endsWith('.')) { out += ch; lastDash = false; }
    else if (!lastDash) { out += '-'; lastDash = true; }
  }
  return out.replace(/[-._]+$/, '');
}

/** Canonical GitHub repo "owner/name" (lower case) or null. */
export function repoKey(url) {
  if (!url) return null;
  const m = String(url).match(/github\.com[/:]([^/\s]+)\/([^/\s#?]+)/i);
  if (!m) return null;
  return `${m[1]}/${m[2].replace(/\.git$/i, '')}`.toLowerCase();
}

export function normalizeRecord(raw, source) {
  const r = {};
  for (const f of RECORD_FIELDS) r[f] = raw[f] == null ? null : String(raw[f]).trim();
  r.titleid = r.titleid ? r.titleid.toUpperCase() : null;
  r.repo = repoKey(r.source_repo);
  r.sources = [source];
  if (raw.pm_id) r.pm_id = raw.pm_id;
  if (raw.extra) r.extra = raw.extra;
  return r;
}

/**
 * Dedup: same GitHub repo or same titleid = one entry. Fields of the first
 * entry win; later entries add sources, pm_id and fill empty fields.
 */
export function dedup(records) {
  const out = [];
  const byRepo = new Map();
  const byTitle = new Map();
  for (const r of records) {
    const hit = (r.repo && byRepo.get(r.repo)) || (r.titleid && byTitle.get(r.titleid));
    if (hit) {
      for (const s of r.sources) if (!hit.sources.includes(s)) hit.sources.push(s);
      for (const f of RECORD_FIELDS) if (!hit[f] && r[f]) hit[f] = r[f];
      if (!hit.repo && r.repo) hit.repo = r.repo;
      if (r.pm_id && !hit.pm_id) hit.pm_id = r.pm_id;
      if (r.extra?.known_ports) hit.extra = { ...r.extra, ...hit.extra };
    } else {
      out.push(r);
    }
    const tgt = hit || r;
    if (tgt.repo) byRepo.set(tgt.repo, tgt);
    if (tgt.titleid) byTitle.set(tgt.titleid, tgt);
  }
  return out;
}

// Words that suggest the program LISTENS on a port (a service), not that it is a network client.
const SERVICE_RE = new RegExp([
  'web ?ui', 'web ?panel', 'web ?interface', 'web ?server', 'web ?remote', 'http server', 'httpd',
  'browser on (?:your|a) (?:phone|pc|computer)', 'from (?:your|a) (?:phone|pc|computer|browser)',
  'on your (?:phone|pc|computer) (?:browser|open)', 'ftp', 'sftp', 'ssh', 'telnet', 'smb', 'samba', 'dlna', 'upnp',
  'nfs', 'webdav', 'server', 'remote control', 'companion', 'qr code', 'port \\d', ':\\d{4,5}', 'rpc',
  'klog', 'listens?', 'api', 'upload', 'transfer', 'file manager', 'web', 'socket', 'debugger', 'gdb',
  'vnc', 'host', 'request', 'phones?', 'served', 'browser', 'toolbox', 'hen\\b', 'netplay', 'multiplayer',
].join('|'), 'i');

/** Recall-oriented prefilter: false negatives are worse than false positives (stage B decides). */
export function prefilter(r) {
  const text = `${r.name || ''} ${r.description || ''}`;
  const reasons = [];
  const m = text.match(SERVICE_RE);
  if (m) reasons.push(`kw:${m[0].toLowerCase()}`);
  if (r.sources.includes('pldmgr') && /network|server|monitor|debug|files/i.test(r.category || '')) {
    reasons.push(`pm-category:${r.category}`);
  }
  if (r.sources.includes('local')) reasons.push('local');
  // Non-games are cheap to scan and descriptions often omit the server part (etaHEN, HSM): keep them all.
  if (!reasons.length && r.kind && !/^game$/i.test(r.kind)) reasons.push(`kind:${r.kind}`);
  return { keep: reasons.length > 0, reasons };
}
