// SPDX-License-Identifier: GPL-3.0-or-later
// Offline mock source: test/fixtures/mock/catalog.json, repos are local fixture dirs (no network).

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

export const id = 'mock';
export const DIR = path.join(path.dirname(fileURLToPath(import.meta.url)), '..', 'test', 'fixtures', 'mock');

export function list({ dir = DIR } = {}) {
  const items = JSON.parse(fs.readFileSync(path.join(dir, 'catalog.json'), 'utf8'));
  return items.map(({ local, ...it }) => ({
    artifact_url: null, sha256: null, icon_url: null, ...it,
    extra: local ? { local_dir: path.join(dir, 'repos', local) } : {},
  }));
}
