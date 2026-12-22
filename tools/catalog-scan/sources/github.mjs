// SPDX-License-Identifier: GPL-3.0-or-later
// GitHub repository search by keywords: payloads that no store lists. The search returns a lot of PC tools,
// save editors and spam, so a record needs to look like something that runs on the console.

import fs from 'node:fs';

export const id = 'github';
export const QUERIES = ['kraken-mount', 'ShadowMountPlus', 'ps5-exporter', 'ps5 payload', 'ps5 homebrew', 'ps5 payload http', 'ps5 payload web',
  'ps5 web ui', 'ps5 elf server', 'ps5 file manager', 'ps5 dashboard', 'ps5 ftp', 'ps5 daemon', 'ps5 mount', 'ps5 save manager',
  'ps5 cheat', 'ps5 fan control', 'ps5 download manager', 'ps5 remote', 'ps5 http server port'];
const RUNS = /payload|homebrew|jailbro|\belf\b|daemon|on[- ]console|etahen|kstuff/i;
const NOT = /windows|desktop|android|\bpc app|esp32|webhost|web ?host|save editor|collection|template|theme|exploit host|repositor(y|ies)|steamos|decky|xbox|trainer|hack 20|flutter|electron/i;

export function accept(r, { minStars = 3 } = {}) {
  const t = `${r.name} ${r.description || ''}`;
  return !r.fork && !r.archived && r.stargazers_count >= minStars && /ps5|prospero|playstation ?5|shadowmount|kraken/i.test(t) && RUNS.test(t) && !NOT.test(t);
}

export function fromData(items) {
  return (items || []).map((r) => ({
    titleid: null, name: r.name, kind: 'payload', category: null, description: r.description || null, version: null,
    source_repo: `https://github.com/${r.full_name}`, artifact_url: null, sha256: null, icon_url: null,
  }));
}

export async function list({ gh, file, queries = QUERIES, minStars } = {}) {
  if (file) return fromData(JSON.parse(fs.readFileSync(file, 'utf8')).filter((r) => accept(r, { minStars })));
  const by = new Map();
  for (const q of queries) {
    for (const sort of ['stars', 'updated']) {
      const j = await gh.get(`search/repositories?q=${encodeURIComponent(q)}&sort=${sort}&per_page=100`);
      for (const r of j?.items || []) if (accept(r, { minStars })) by.set(r.full_name, r);
    }
  }
  return fromData([...by.values()]);
}
