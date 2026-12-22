// SPDX-License-Identifier: GPL-3.0-or-later
// End-to-end on the mock source: no network, no clones.
import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import * as mock from '../sources/mock.mjs';
import { ingest, scanRecords, evidenceRows, shards, build } from '../lib/pipeline.mjs';
import { scanTree } from '../lib/scan.mjs';
import { compact, validate } from '../lib/signature.mjs';
import { reviewMarkdown } from '../lib/report.mjs';

const scanner = async (rec) => (rec.extra?.local_dir ? scanTree(rec.extra.local_dir) : { rows: [], error: 'offline' });

async function runMock() {
  const recs = ingest([{ source: 'mock', items: mock.list() }]);
  return { recs, results: await scanRecords(recs, { scanner }) };
}

test('mock pipeline: classes and evidence', async () => {
  const { recs, results } = await runMock();
  assert.equal(recs.find((r) => r.titleid === 'MOCK00005').prefilter.keep, false);
  const cls = Object.fromEntries(results.map((x) => [x.rec.titleid, x.summary.cls]));
  assert.deepEqual(cls, { MOCK00001: 'service', MOCK00002: 'service', MOCK00003: 'none', MOCK00004: 'ambiguous' });
  const web = results.find((x) => x.rec.titleid === 'MOCK00001').summary.ports;
  assert.deepEqual(web.map((p) => [p.port, p.confidence, p.kind]), [[8765, 'high', 'http']]);
  const ftp = results.find((x) => x.rec.titleid === 'MOCK00002').summary.ports[0];
  assert.deepEqual([ftp.port, ftp.kind, ftp.confidence], [2121, 'ftp', 'medium']);
  const ev = evidenceRows(results);
  assert.ok(ev.every((e) => e.titleid && e.file && e.rule && e.confidence));
  assert.ok(!ev.some((e) => e.port === 9021), 'loader port must be ignored');
  assert.equal(shards(results, {}).length, 1);
});

test('mock pipeline: build with overrides, compact, review', async () => {
  const { results } = await runMock();
  const overrides = { MOCK00004: { ports: [{ port: 7777, proto: 'tcp' }], kind: 'tcp', confidence: 'low', note: 'manual' },
    MOCK00002: { verified: true } };
  const src = build(results, { overrides, sources: ['mock'], generated: 'T' });
  assert.deepEqual(validate(src), []);
  const ids = src.signatures.map((s) => s.id);
  assert.deepEqual(ids, ['mock-companion', 'mock-ftpd', 'mock-web-panel']);
  const web = src.signatures.find((s) => s.id === 'mock-web-panel');
  assert.equal(web.url, 'http://{host}:8765/');
  assert.ok(web.evidence.length >= 2);
  assert.equal(src.signatures.find((s) => s.id === 'mock-ftpd').url, 'ftp://{host}:2121/');
  const c = compact(src);
  assert.equal(c.signatures.length, 3, 'low included: the matcher needs evidence anyway');
  assert.ok(c.signatures.every((s) => !('evidence' in s) && !Object.values(s.match).includes(null)));
  const md = reviewMarkdown(src, results, overrides);
  assert.match(md, /mock-companion/);
  assert.match(md, /Неразобранные неоднозначные записи \(этап C\): 0/);
});

test('committed data/signatures*.json are valid and consistent', () => {
  const data = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..', '..', 'data');
  if (!fs.existsSync(path.join(data, 'signatures.src.json'))) return;
  const src = JSON.parse(fs.readFileSync(path.join(data, 'signatures.src.json'), 'utf8'));
  const out = JSON.parse(fs.readFileSync(path.join(data, 'signatures.json'), 'utf8'));
  assert.deepEqual(validate(src), []);
  assert.deepEqual(validate(out), []);
  assert.deepEqual(out, compact(src));
  for (const s of src.signatures) assert.ok(s.evidence?.length || s.note, `${s.id}: needs evidence or note`);
});
