// SPDX-License-Identifier: GPL-3.0-or-later
// Local checkouts (~/ps5work/*) as an extra source: each top-level git repo is one record,
// scanned in place (read-only, never executed). payloads.json inside gives pm_id.

import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { pmSlug } from '../lib/normalize.mjs';

export const id = 'local';

export function list({ root = path.join(process.env.HOME || '', 'ps5work') } = {}) {
  if (!fs.existsSync(root)) return [];
  const out = [];
  for (const name of fs.readdirSync(root).sort()) {
    const dir = path.join(root, name);
    if (!fs.existsSync(path.join(dir, '.git'))) continue;
    let remote = null;
    try {
      remote = execFileSync('git', ['-C', dir, 'remote', 'get-url', 'origin'], { encoding: 'utf8' }).trim();
    } catch { /* no origin */ }
    if (remote && !/github\.com/.test(remote)) remote = null;
    let pm = null;
    try { pm = JSON.parse(fs.readFileSync(path.join(dir, 'payloads.json'), 'utf8')).payloads?.[0] || null; } catch { /* none */ }
    out.push({
      titleid: null, name: pm?.name || name, kind: 'local', category: pm?.category || null,
      description: pm?.description || null, version: pm?.version || null,
      source_repo: remote ? remote.replace(/^git@github\.com:/, 'https://github.com/').replace(/\.git$/, '') : null,
      artifact_url: null, sha256: null, icon_url: null, pm_id: pm ? pm.id || pmSlug(pm.name) : undefined,
      extra: { local_dir: dir },
    });
  }
  return out;
}
