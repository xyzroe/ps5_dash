// SPDX-License-Identifier: GPL-3.0-or-later
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, writeFileSync, readFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { createHash } from 'node:crypto';
import { buildCatalog, main } from '../scripts/gen-payloads-json.mjs';

const SHA = 'a'.repeat(64);

test('catalog matches the Payload Manager schema', () => {
  const c = buildCatalog({ version: 'v1.2.3', sha256: SHA, date: '2026-12-23' });
  assert.equal(c.name, 'ps5-dash');
  assert.equal(c.payloads.length, 1);
  const p = c.payloads[0];
  assert.equal(p.id, 'ps5-dash');
  assert.match(p.id, /^[a-z0-9._-]+$/);
  assert.equal(p.filename, 'ps5-dash.elf');
  assert.equal(p.url, 'https://github.com/xyzroe/ps5_dash/releases/download/v1.2.3/ps5-dash.elf');
  assert.equal(p.version, 'v1.2.3');
  assert.equal(p.last_update, '2026-12-23');
  assert.equal(p.checksum, SHA);
  for (const k of ['name', 'category', 'description', 'author', 'source', 'source_direct']) assert.ok(p[k], k);
});

test('rejects bad input', () => {
  assert.throws(() => buildCatalog({ version: '1.2.3', sha256: SHA, date: '2026-12-23' }));
  assert.throws(() => buildCatalog({ version: 'v1.2.3', sha256: 'xyz', date: '2026-12-23' }));
  assert.throws(() => buildCatalog({ version: 'v1.2.3', sha256: SHA, date: '23.12.2026' }));
});

test('CLI hashes the ELF and writes the file', () => {
  const d = mkdtempSync(join(tmpdir(), 'pj-'));
  const elf = join(d, 'x.elf'), out = join(d, 'payloads.json');
  writeFileSync(elf, 'ELF-bytes');
  main(['--version', 'v0.1.0', '--elf', elf, '--date', '2026-01-02', '--out', out]);
  const j = JSON.parse(readFileSync(out, 'utf8'));
  assert.equal(j.payloads[0].checksum, createHash('sha256').update('ELF-bytes').digest('hex'));
  assert.equal(j.payloads[0].version, 'v0.1.0');
  // Payload Manager shows an icon only through icons_url + icon_key
  const icons = JSON.parse(readFileSync(join(d, j.icons_url), 'utf8')).icons;
  const uri = icons[j.payloads[0].icon_key];
  assert.match(uri, /^data:image\/svg\+xml;base64,[A-Za-z0-9+/]+=*$/);
  assert.ok(uri.length <= 12288);
});
