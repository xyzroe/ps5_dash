// SPDX-License-Identifier: GPL-3.0-or-later
// Solanum store: Oliv3rmoon/Solanum-Catalog catalog.json (~155 apps, title_id, repo, pinned release sha256).

import fs from 'node:fs';

export const id = 'solanum';
export const CATALOG_REPO = 'Oliv3rmoon/Solanum-Catalog';

export function fromData(json) {
  return (json?.apps || []).map((a) => ({
    titleid: a.title_id || null, name: a.name, kind: 'app', category: a.category || null,
    description: a.summary || null, version: a.release?.tag || null,
    source_repo: a.repo ? `https://github.com/${a.repo}` : null,
    artifact_url: a.repo && a.release?.tag && a.release?.asset
      ? `https://github.com/${a.repo}/releases/download/${a.release.tag}/${a.release.asset}` : null,
    sha256: a.release?.sha256 || null, icon_url: null,
    extra: { solanum_id: a.id, tags: a.tags || [] },
  }));
}

export async function list({ gh, file } = {}) {
  const json = file ? JSON.parse(fs.readFileSync(file, 'utf8'))
    : JSON.parse(await gh.get(`repos/${CATALOG_REPO}/contents/catalog.json`, { raw: true }));
  return fromData(json);
}
