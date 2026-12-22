// SPDX-License-Identifier: GPL-3.0-or-later
// Stage D cache: JSON files under tools/catalog-scan/.cache/ (gitignored).
// Scan results are keyed by titleid+version+sha256, so unchanged entries are not rescanned.

import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';

export class Cache {
  constructor(dir) {
    this.dir = dir;
    if (dir) fs.mkdirSync(dir, { recursive: true });
    this.mem = new Map();
  }
  file(key) {
    const h = crypto.createHash('sha256').update(key).digest('hex').slice(0, 32);
    return path.join(this.dir, h.slice(0, 2), `${h}.json`);
  }
  get(key) {
    if (this.mem.has(key)) return this.mem.get(key);
    if (!this.dir) return undefined;
    try {
      const v = JSON.parse(fs.readFileSync(this.file(key), 'utf8'));
      if (v.key !== key) return undefined;
      this.mem.set(key, v.data);
      return v.data;
    } catch { return undefined; }
  }
  set(key, data) {
    this.mem.set(key, data);
    if (!this.dir) return;
    const f = this.file(key);
    fs.mkdirSync(path.dirname(f), { recursive: true });
    fs.writeFileSync(f, JSON.stringify({ key, data }));
  }
}

export const scanKey = (r) => `scan:v3:${r.titleid || r.repo}|${r.version || ''}|${r.sha256 || ''}`;
