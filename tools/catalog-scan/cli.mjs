#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
// ps5-dash catalog-scan: store catalogs -> network-service signatures. Host/CI only.
// Usage:
//   node cli.mjs scan  [--sources prosperostore,solanum,pldmgr,local,ps5elfs,github] [--work DIR] [--catalog-dir D] [--index F] [--pm-file F]
//   node cli.mjs build [--work DIR]            # overrides + scan -> data/signatures*.json, docs/signatures-review.md
//   node cli.mjs titleid DASH10000 [--work DIR] # collision check against all ingested stores
// Work dir (clones, artifacts, shards) defaults to $CATALOG_SCAN_WORK or /tmp/ps5dash-cs — never inside the repo.

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { Cache } from './lib/cache.mjs';
import { GhClient } from './lib/gh.mjs';
import { ingest, scanRecords, evidenceRows, shards, build } from './lib/pipeline.mjs';
import { scanTree, cloneSource, scanArtifact } from './lib/scan.mjs';
import { compact } from './lib/signature.mjs';
import { reviewMarkdown, collisions } from './lib/report.mjs';
import { LLM_OUTPUT_SCHEMA } from './lib/shards.mjs';
import * as prospero from './sources/prosperostore.mjs';
import * as pldmgr from './sources/pldmgr.mjs';
import * as local from './sources/local.mjs';
import * as mock from './sources/mock.mjs';
import * as solanum from './sources/solanum.mjs';
import * as ps5elfs from './sources/ps5elfs.mjs';
import * as github from './sources/github.mjs';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO = path.resolve(HERE, '..', '..');
const DATA = path.join(REPO, 'data');

function args(argv) {
  const o = { _: [] };
  for (let i = 0; i < argv.length; i++) {
    if (argv[i].startsWith('--')) o[argv[i].slice(2)] = argv[i + 1]?.startsWith('--') || argv[i + 1] === undefined ? true : argv[++i];
    else o._.push(argv[i]);
  }
  return o;
}
const log = (...a) => console.error('[catalog-scan]', ...a);
const readJson = (f, d) => { try { return JSON.parse(fs.readFileSync(f, 'utf8')); } catch { return d; } };

function workDir(o) {
  const w = path.resolve(o.work || process.env.CATALOG_SCAN_WORK || '/tmp/ps5dash-cs');
  if (w.startsWith(REPO + path.sep)) throw new Error(`work dir ${w} is inside the repo`);
  fs.mkdirSync(w, { recursive: true });
  return w;
}

async function collect(o, gh) {
  const want = String(o.sources || 'prosperostore,solanum,pldmgr,local,ps5elfs,github').split(',');
  const lists = [];
  for (const s of want) {
    if (s === 'prosperostore') lists.push({ source: s, items: await prospero.list({ gh, dir: o['catalog-dir'], indexFile: o.index }) });
    else if (s === 'pldmgr') lists.push({ source: s, items: await pldmgr.list({ files: o['pm-file'] ? String(o['pm-file']).split(',') : [] }) });
    else if (s === 'local') lists.push({ source: s, items: local.list({ root: o['local-root'] }) });
    else if (s === 'solanum') lists.push({ source: s, items: await solanum.list({ gh, file: o['solanum-file'] }) });
    else if (s === 'ps5elfs') lists.push({ source: s, items: await ps5elfs.list({ gh, file: o['ps5elfs-file'] }) });
    else if (s === 'github') lists.push({ source: s, items: await github.list({ gh, file: o['github-file'] }) });
    else if (s === 'mock') lists.push({ source: s, items: mock.list() });
    else throw new Error(`unknown source ${s}`);
    log(`source ${s}: ${lists.at(-1).items.length} records`);
  }
  return lists;
}

function makeScanner(work) {
  return async (rec) => {
    if (rec.extra?.local_dir) return { ...scanTree(rec.extra.local_dir), ref: 'local' };
    const c = await cloneSource(rec, work);
    if (c) {
      const res = scanTree(c.dir);
      fs.rmSync(c.dir, { recursive: true, force: true });
      return { ...res, ref: c.ref };
    }
    const a = await scanArtifact(rec, work);
    if (a && !a.error) return { ...a, fromArtifact: true, ref: 'artifact' };
    return { rows: [], hasServerApi: false, error: a?.error || 'no source and no artifact' };
  };
}

async function cmdScan(o) {
  const work = workDir(o);
  const cache = new Cache(o.cache || path.join(HERE, '.cache'));
  const gh = new GhClient({ cache, log });
  const lists = await collect(o, gh);
  const recs = ingest(lists);
  fs.writeFileSync(path.join(work, 'records.json'), JSON.stringify(recs, null, 1));
  log(`ingest: ${recs.length} records, ${recs.filter((r) => r.prefilter.keep).length} kept by prefilter`);
  const results = await scanRecords(recs, { scanner: makeScanner(work), cache: o['no-cache'] ? null : cache, concurrency: Number(o.jobs || 4), log });
  fs.writeFileSync(path.join(work, 'scan.json'), JSON.stringify(results));
  fs.writeFileSync(path.join(work, 'evidence.jsonl'), evidenceRows(results).map((r) => JSON.stringify(r)).join('\n') + '\n');
  const overrides = readJson(path.join(DATA, 'signatures.overrides.json'), {}).overrides || {};
  const sh = shards(results, overrides);
  fs.rmSync(path.join(work, 'shards'), { recursive: true, force: true });
  fs.mkdirSync(path.join(work, 'shards'), { recursive: true });
  sh.forEach((s, i) => fs.writeFileSync(path.join(work, 'shards', `shard-${String(i + 1).padStart(2, '0')}.json`), JSON.stringify(s, null, 1)));
  fs.writeFileSync(path.join(work, 'shards', 'output.schema.json'), JSON.stringify(LLM_OUTPUT_SCHEMA, null, 1));
  const by = {}; for (const x of results) by[x.summary.cls] = (by[x.summary.cls] || 0) + 1;
  log(`classes: ${JSON.stringify(by)}; shards for stage C: ${sh.length}; gh requests: ${gh.requests}`);
}

function cmdBuild(o) {
  const work = workDir(o);
  const results = readJson(path.join(work, 'scan.json'), null);
  if (!results) throw new Error('run `scan` first');
  const ov = readJson(path.join(DATA, 'signatures.overrides.json'), {});
  const sources = [...new Set(results.flatMap((x) => x.rec.sources))];
  const src = build(results, { overrides: ov.overrides || {}, extra: ov.extra || [], sources });
  fs.writeFileSync(path.join(DATA, 'signatures.src.json'), JSON.stringify(src, null, 1) + '\n');
  fs.writeFileSync(path.join(DATA, 'signatures.json'), JSON.stringify(compact(src)) + '\n');
  fs.writeFileSync(path.join(REPO, 'docs', 'signatures-review.md'), reviewMarkdown(src, results, ov.overrides || {}));
  log(`signatures: ${src.signatures.length} (compact ${compact(src).signatures.length})`);
}

function cmdTitleid(o) {
  const work = workDir(o);
  const recs = readJson(path.join(work, 'records.json'), []);
  const extra = readJson(path.join(work, 'taken-titleids.json'), []);
  const r = collisions(o._[1] || 'DASH10000', [...recs.map((x) => x.titleid).filter(Boolean), ...extra]);
  console.log(JSON.stringify(r, null, 1));
}

const o = args(process.argv.slice(2));
const cmd = { scan: cmdScan, build: cmdBuild, titleid: cmdTitleid }[o._[0]];
if (!cmd) { console.error('usage: cli.mjs scan|build|titleid'); process.exit(2); }
Promise.resolve(cmd(o)).catch((e) => { console.error(e.stack || e); process.exit(1); });
