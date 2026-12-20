#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
// i18n completeness checker (idea from Transmission-PS5 tools/web-i18n-check.js): every key used in web/src exists
// in every locale (plural keys need the forms of that language), no locale has keys the others lack (except plural
// forms), and no key is unused. Keys built at run time are declared in the source with a comment
//   // i18n-dynamic: state.* live.*
//   node tools/i18n-check.mjs [web dir]     exit 1 on problems
import fs from 'node:fs';
import path from 'node:path';

const web = process.argv[2] || path.join(path.dirname(new URL(import.meta.url).pathname), '..', 'web');
const PLURAL = { en: ['one', 'other'], ru: ['one', 'few', 'many'] };
const locDir = path.join(web, 'locales');
const locales = {};
for (const f of fs.readdirSync(locDir).filter((n) => n.endsWith('.json'))) locales[f.slice(0, -5)] = JSON.parse(fs.readFileSync(path.join(locDir, f), 'utf8'));
const used = new Set(), dynamic = [];
const walk = (d) => fs.readdirSync(d, { withFileTypes: true }).flatMap((e) => e.isDirectory() ? walk(path.join(d, e.name)) : [path.join(d, e.name)]);
for (const f of walk(path.join(web, 'src')).filter((n) => /\.(ts|js)$/.test(n))) {
  const s = fs.readFileSync(f, 'utf8');
  for (const m of s.matchAll(/\bt\(\s*'([a-z0-9_]+\.[a-z0-9_.]*[a-z0-9_])'\s*[,)]/g)) used.add(m[1]);
  for (const m of s.matchAll(/i18n-dynamic:([^\n]*)/g)) dynamic.push(...m[1].trim().split(/\s+/).map((p) => p.replace(/\*$/, '')));
}
const problems = [];
const strip = (k) => k.replace(/_(one|few|many|other)$/, '');
for (const [lang, dict] of Object.entries(locales)) {
  const forms = PLURAL[lang] || PLURAL.en;
  for (const k of used) {
    if (dict[k] !== undefined) continue;
    const pf = forms.filter((f) => dict[k + '_' + f] === undefined);
    if (pf.length === forms.length) problems.push(`${lang}: missing key ${k}`);
    else if (pf.length) problems.push(`${lang}: ${k} lacks plural forms ${pf.join(',')}`);
  }
  for (const k of Object.keys(dict)) {
    const base = strip(k);
    if (!used.has(k) && !used.has(base) && !dynamic.some((p) => k.startsWith(p))) problems.push(`${lang}: unused key ${k}`);
    for (const [other, od] of Object.entries(locales)) {
      if (other === lang) continue;
      if (od[k] === undefined && od[base] === undefined && !Object.keys(od).some((x) => strip(x) === base)) problems.push(`${other}: missing key ${k} (present in ${lang})`);
    }
    if (typeof dict[k] !== 'string' || !dict[k].trim()) problems.push(`${lang}: empty text for ${k}`);
  }
}
const uniq = [...new Set(problems)];
if (uniq.length) { console.error('i18n-check: ' + uniq.length + ' problem(s)\n  ' + uniq.join('\n  ')); process.exit(1); }
console.log(`i18n-check OK: ${Object.keys(locales).join(', ')}; ${used.size} keys used, dynamic prefixes: ${dynamic.join(' ') || '-'}`);
