// SPDX-License-Identifier: GPL-3.0-or-later
// ProsperoStore: darkxex/ps5-homebrew-catalog apps/<TITLEID>.json (source_repo, artifact_url, sha256)
// joined with https://prosperostore.net/api/v1/index.json (status, content_version, owner).

import fs from 'node:fs';
import path from 'node:path';

export const id = 'prosperostore';
export const CATALOG_REPO = 'darkxex/ps5-homebrew-catalog';
export const INDEX_URL = 'https://prosperostore.net/api/v1/index.json';

/** Pure join, used by tests with fixtures. */
export function fromData(apps, index) {
  const idx = new Map();
  for (const a of index?.apps || []) {
    if (!idx.has(a.titleid)) idx.set(a.titleid, []);
    idx.get(a.titleid).push(a);
  }
  return apps.map((a) => {
    const meta = (idx.get(a.titleid) || [])[0];
    return {
      titleid: a.titleid, name: a.name, kind: a.kind, category: a.category, description: a.description,
      version: a.version, source_repo: a.source_repo || null, artifact_url: a.artifact_url || null,
      sha256: a.sha256 || null, icon_url: a.icon_url || meta?.icon_small || null,
      extra: { status: meta?.status || (a.internalOnly ? 'internal' : 'unlisted'), owner: meta?.owner || null },
    };
  });
}

/** Lists apps. `dir` = an unpacked catalog tarball (offline), else fetched via gh. */
export async function list({ gh, dir, indexFile, fetchImpl = fetch } = {}) {
  let apps;
  if (dir) {
    const d = path.join(dir, 'apps');
    apps = fs.readdirSync(d).filter((f) => f.endsWith('.json')).sort()
      .map((f) => JSON.parse(fs.readFileSync(path.join(d, f), 'utf8')));
  } else {
    const tree = await gh.get(`repos/${CATALOG_REPO}/contents/apps`);
    apps = [];
    for (const e of tree.filter((x) => x.name.endsWith('.json'))) {
      apps.push(JSON.parse(await gh.get(`repos/${CATALOG_REPO}/contents/apps/${e.name}`, { raw: true })));
    }
  }
  let index = null;
  try {
    index = indexFile ? JSON.parse(fs.readFileSync(indexFile, 'utf8'))
      : await (await fetchImpl(INDEX_URL)).json();
  } catch { index = null; }
  return fromData(apps, index);
}

/** All titleids known to the store (catalog + index), for collision checks. */
export function takenTitleIds(apps, index) {
  const s = new Set(apps.map((a) => a.titleid));
  for (const a of index?.apps || []) s.add(a.titleid);
  for (const a of index?.shared || []) s.add(a.titleid);
  return s;
}
