#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
// Generate payloads.json for PS5 Payload Manager (itsPLK/ps5-payload-manager, CUSTOM_REPOSITORIES.md).
//   node scripts/gen-payloads-json.mjs --version v0.1.0 --elf build/ps5-dash.elf [--date 2026-12-23]
//        [--repo xyzroe/ps5_dash] [--out payloads.json]
// url points to the release asset of that tag; checksum = sha256 of the ELF.
import { createHash } from 'node:crypto';
import { readFileSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { pathToFileURL } from 'node:url';

// Payload Manager takes icons only from a separate catalog of data URIs, each at most 12288 chars.
export function buildIcons(svg = readFileSync(new URL('../assets/icon.svg', import.meta.url))) {
  const uri = `data:image/svg+xml;base64,${Buffer.from(svg).toString('base64')}`;
  if (uri.length > 12288) throw new Error(`icon too big for Payload Manager: ${uri.length}`);
  return { icons: { 'ps5-dash': uri } };
}

export function buildCatalog({ version, sha256, date, repo = 'xyzroe/ps5_dash' }) {
  if (!/^v\d+\.\d+\.\d+$/.test(version)) throw new Error(`bad version: ${version}`);
  if (!/^[0-9a-f]{64}$/.test(sha256)) throw new Error('bad sha256');
  if (!/^\d{4}-\d{2}-\d{2}$/.test(date)) throw new Error(`bad date: ${date}`);
  const base = `https://github.com/${repo}`;
  return {
    name: 'ps5-dash',
    icons_url: 'icons.json', // relative to the catalog URL
    payloads: [{
      id: 'ps5-dash',
      name: 'PS5 Dash',
      filename: 'ps5-dash.elf',
      url: `${base}/releases/download/${version}/ps5-dash.elf`,
      version,
      last_update: date,
      checksum: sha256,
      category: 'Networking & Servers',
      description: 'Dashboard of all web services on the console (tiles with online/offline status), port 10000',
      author: 'xyzroe',
      icon_key: 'ps5-dash',
      source: `${base}/releases`,
      source_direct: `${base}/releases/download/${version}/ps5-dash.elf`,
    }],
  };
}

function arg(argv, name, def) {
  const i = argv.indexOf(`--${name}`);
  if (i < 0) { if (def === undefined) throw new Error(`--${name} is required`); return def; }
  return argv[i + 1];
}

export function main(argv) {
  const elf = arg(argv, 'elf');
  const sha256 = createHash('sha256').update(readFileSync(elf)).digest('hex');
  const cat = buildCatalog({
    version: arg(argv, 'version'), sha256,
    date: arg(argv, 'date', new Date().toISOString().slice(0, 10)),
    repo: arg(argv, 'repo', 'xyzroe/ps5_dash'),
  });
  const json = JSON.stringify(cat, null, 2) + '\n';
  const out = arg(argv, 'out', '');
  if (out) {
    writeFileSync(out, json);
    writeFileSync(join(dirname(out), 'icons.json'), JSON.stringify(buildIcons(), null, 2) + '\n');
  } else process.stdout.write(json);
  return cat;
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) main(process.argv.slice(2));
