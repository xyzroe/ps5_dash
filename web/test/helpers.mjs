// SPDX-License-Identifier: GPL-3.0-or-later
import { build } from 'esbuild';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from 'node:child_process';

const here = path.dirname(new URL(import.meta.url).pathname);
export const webDir = path.join(here, '..');

/** pure TS modules bundled to one ESM file and imported */
export async function loadUnits() {
  const out = path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'ps5dash-units-')), 'units.mjs');
  await build({ entryPoints: [path.join(here, 'entry.ts')], bundle: true, format: 'esm', platform: 'neutral', outfile: out, logLevel: 'error' });
  return import(out);
}

/** web/dist built by the Makefile (same command as the ELF build) */
export function ensureDist() {
  execFileSync('make', ['-s', '-C', path.join(webDir, '..'), 'web'], { stdio: 'inherit' });
  return path.join(webDir, 'dist');
}
