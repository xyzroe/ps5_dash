// SPDX-License-Identifier: GPL-3.0-or-later
// Payload Manager repositories (payloads.json). Gives pm_id (= "id" or slot_slug(name), as PM does).

import fs from 'node:fs';
import { pmSlug } from '../lib/normalize.mjs';

export const id = 'pldmgr';
export const DEFAULT_URLS = ['https://itsplk.github.io/ps5-payloads-mirror/payloads.json'];

function repoFrom(p) {
  for (const u of [p.source, p.source_direct, p.url]) {
    const m = String(u || '').match(/https:\/\/github\.com\/([^/]+\/[^/]+)/);
    if (m && !/ps5-payloads-mirror/i.test(m[1])) return `https://github.com/${m[1]}`;
  }
  return null;
}

export function fromData(json) {
  const items = Array.isArray(json) ? json : json?.payloads || [];
  return items.filter((p) => p && p.name).map((p) => ({
    titleid: null, name: p.name, kind: 'payload', category: p.category || null,
    description: p.description || null, version: p.version || null, source_repo: repoFrom(p),
    artifact_url: p.source_direct || p.url || null, sha256: p.checksum || null, icon_url: null,
    pm_id: p.id || pmSlug(p.name),
  }));
}

export async function list({ urls = DEFAULT_URLS, files = [], fetchImpl = fetch } = {}) {
  const out = [];
  for (const f of files) out.push(...fromData(JSON.parse(fs.readFileSync(f, 'utf8'))));
  if (!files.length) {
    for (const u of urls) out.push(...fromData(await (await fetchImpl(u)).json()));
  }
  return out;
}
