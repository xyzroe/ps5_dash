// SPDX-License-Identifier: GPL-3.0-or-later
// What a service looks like from outside, taken from its sources: the <title> of the pages it serves and the
// process name it sets. A port alone proves nothing (8080, 8888 ... are shared by many apps); these do.

const GENERIC = /^(index( of)?|home|main|document|error|not found|\d{3}\b.*|loading.*|untitled|log ?in|settings|vite.*|react app|dashboard|status|test.*|title|bad request|forbidden|unauthorized|web ?ui|ps5|page|demo|example.*|readme|api|admin|payload|manager|setup)$/i;
const SKIP = /(^|\/)(docs?|tests?|testing|examples?|samples?|fixtures?|site|website|gh-pages|store|node_modules|third[_-]?party|vendor|external|extern|deps|subprojects|screenshots?|\.github|references?)(\/|$)/i;

const ENT = { amp: '&', lt: '<', gt: '>', quot: '"', '#39': "'", mdash: '—', ndash: '–', middot: '·', nbsp: ' ' };

/** Static, useful part of a title: entities decoded, cut at the first template placeholder; '' if nothing is left. */
export function cleanTitle(raw) {
  let t = String(raw).replace(/&(\w+|#39);/g, (m, k) => ENT[k] ?? m);
  t = t.split(/%[-0-9.*]*[a-zA-Z]|\[\[|\$?\{|__[A-Z]|<%|\\[nrt"]|"\s|@[A-Z_]+@|<\?/)[0];
  t = t.replace(/\s+/g, ' ').trim().replace(/[\s([·|:,–—-]+v?$/i, '').replace(/\s+v?\d+(\.\d+)*$/i, '').trim();
  return t.length >= 4 && /^[\p{L}\d]/u.test(t) && !/[;{}=`\\]|\*\//.test(t) && !GENERIC.test(t) ? t : '';
}

export function extractTitles(text, file) {
  if (SKIP.test(file) || /(^|\/)(readme|changelog)/i.test(file)) return [];
  const out = [];
  const re = /<title(?:\s[^>]*)?>([^<]{2,120})<\s*\/title/gi;   // not <TITLEID> in comments and paths
  let m;
  while ((m = re.exec(text))) {
    const title = cleanTitle(m[1]);
    if (title) out.push({ title, file: `${file}:${text.slice(0, m.index).split('\n').length}` });
    if (out.length >= 10) break;
  }
  return out;
}

/** Names passed to SYS_thr_set_name (what KERN_PROC reports as the command of a payload). */
export function extractProcs(text, file) {
  if (SKIP.test(file)) return [];
  const out = [];
  const re = /SYS_thr_set_name\s*,\s*-1L?\s*,\s*(?:"([^"%]{4,31})"|([A-Z][A-Z0-9_]+))\s*\)/g;
  let m;
  while ((m = re.exec(text))) {
    const at = `${file}:${text.slice(0, m.index).split('\n').length}`;
    out.push(m[1] ? { name: m[1], file: at } : { ref: m[2], file: at });
  }
  return out;
}

/** `#define PAYLOAD_NAME "x.elf"` / `-DPAYLOAD_NAME=\"x.elf\"` into defs (first one wins). */
export function extractNameDefs(text, defs) {
  const re = /(?:#\s*define\s+|-D)(\w*NAME\w*)[\s=]+[\\'"]*"([^"\\%]{4,31})/g;
  let m;
  while ((m = re.exec(text))) if (!(m[1] in defs)) defs[m[1]] = m[2];
}

const STOP = new Set(['ps5', 'ps4', 'the', 'for', 'web', 'app', 'and', 'payload', 'manager', 'server', 'game', 'games', 'home', 'store', 'file', 'plus', 'center', 'port', 'native', 'player', 'media']);
export const tokens = (s) => String(s || '').replace(/([a-z])([A-Z])/g, '$1 $2').toLowerCase().split(/[^a-z0-9]+/).filter((x) => x.length >= 3);
const squash = (s) => String(s || '').toLowerCase().replace(/[^a-z0-9]/g, '');

/** 1 if the title names the app (so it identifies it on any port). */
export function titleNamesApp(title, rec) {
  const names = [rec.name, (rec.repo || '').split('/')[1]].filter(Boolean);
  const t = squash(title);
  for (const n of names) {
    const s = squash(n).replace(/^ps[45]|ps[45]$/g, '');
    if (s.length >= 5 && t.includes(s)) return true;
    const own = tokens(n).filter((x) => !STOP.has(x));
    if (own.length && own.some((x) => x.length >= 5) && own.every((x) => t.includes(x))) return true;
  }
  return false;
}

export const escRe = (s) => String(s).replace(/[\\^$.*+?()[\]{}|]/g, '\\$&');

/** Titles of a record, best first: [{title, file, own}] (own = names the app); at most 3 distinct. */
export function pickTitles(rows, rec) {
  const seen = new Map();
  for (const row of rows || []) {
    const r = { ...row, title: cleanTitle(row.title) };
    if (!r.title) continue;
    const k = r.title.toLowerCase();
    if (!seen.has(k)) seen.set(k, { ...r, own: titleNamesApp(r.title, rec), n: 0 });
    seen.get(k).n++;
  }
  const all = [...seen.values()];
  const own = all.filter((x) => x.own);
  if (own.length) return own.sort((a, b) => a.title.length - b.title.length).slice(0, 3);
  // without the app's name only an unambiguous title is usable, and only together with the port
  return all.length === 1 ? all : [];
}

/** Process regex from the names set in code and the payload file name (`kraken-mount_v1.2.elf` -> `^kraken-mount`). */
export function pickProcess(rows, rec) {
  const files = [rec.artifact_url].filter((u) => /\.elf$/i.test(u || '')).map((u) => decodeURIComponent(u.split('/').pop()));
  const cand = [];
  for (const n of [...(rows || []).map((r) => r.name), ...files]) {
    const base = n.replace(/\.(elf|bin|self)$/i, '').replace(/[-_ .]*(v?\d+(\.\d+)+.*|v\d+.*)$/i, '');
    if (base.length < 5 || /^(payload|main|ps5|homebrew|worker|server|http|accept|thread|elfldr|web-?ui|launcher|daemon|eboot|ps5-payload)/i.test(base)) continue;
    if (!cand.includes(base)) cand.push(base);
  }
  // several names (helpers, workers): only one that belongs to the app's own name will do
  const names = squash(`${rec.name || ''} ${(rec.repo || '').split('/')[1] || ''}`);
  const own = cand.find((b) => names.includes(squash(b).slice(0, 8)));
  const best = own || (cand.length === 1 ? cand[0] : null);
  return best ? `^${escRe(best.slice(0, 16))}` : null;
}
