// SPDX-License-Identifier: GPL-3.0-or-later
import test from 'node:test';
import { cleanTitle, extractTitles, extractProcs, extractNameDefs, pickProcess, titleNamesApp } from '../lib/fingerprint.mjs';
import { titleRe, mergeForks, proof } from '../lib/signature.mjs';
import { fromData as ghFrom, accept as ghAccept } from '../sources/github.mjs';
import { fromData as elfsFrom } from '../sources/ps5elfs.mjs';
import assert from 'node:assert/strict';
import { pmSlug, repoKey, dedup, normalizeRecord, prefilter } from '../lib/normalize.mjs';
import { scanText, isPort } from '../lib/rules.mjs';
import { summarize, portConfidence } from '../lib/confidence.mjs';
import { parseInclude, GhClient } from '../lib/gh.mjs';
import { Cache, scanKey } from '../lib/cache.mjs';
import { collisions } from '../lib/report.mjs';
import { makeShards, verdictsToOverrides, LLM_OUTPUT_SCHEMA } from '../lib/shards.mjs';
import { fromData as prosperoFrom } from '../sources/prosperostore.mjs';
import { fromData as pmFrom } from '../sources/pldmgr.mjs';

test('pmSlug matches Payload Manager slot_slug', () => {
  assert.equal(pmSlug('ps5upload'), 'ps5upload');
  assert.equal(pmSlug('etaHEN (beta) v2'), 'etahen-beta-v2');
  assert.equal(pmSlug('  FTP Server!! '), 'ftp-server');
  assert.equal(pmSlug('a__b..c.'), 'a__b.-c'); // same as C: second dot is a separator
});

test('repoKey + dedup by repo and titleid', () => {
  assert.equal(repoKey('https://github.com/Foo/Bar.git'), 'foo/bar');
  const a = normalizeRecord({ titleid: 'abcd00001', name: 'A', source_repo: 'https://github.com/x/y' }, 'prosperostore');
  const b = normalizeRecord({ name: 'A pm', source_repo: 'https://github.com/X/Y/releases', pm_id: 'a-pm' }, 'pldmgr');
  const c = normalizeRecord({ titleid: 'ABCD00001', name: 'dup' }, 'other');
  const out = dedup([a, b, c]);
  assert.equal(out.length, 1);
  assert.equal(out[0].titleid, 'ABCD00001');
  assert.equal(out[0].pm_id, 'a-pm');
  assert.deepEqual(out[0].sources, ['prosperostore', 'pldmgr', 'other']);
});

test('prefilter keeps service-like descriptions, drops plain games', () => {
  const r = (d, extra = {}) => prefilter({ name: 'x', description: d, sources: ['prosperostore'], ...extra });
  assert.equal(r('FTP server for the PS5').keep, true);
  assert.equal(r('Open the web UI from your phone').keep, true);
  assert.equal(r('A platformer with 60 fps', { kind: 'game' }).keep, false);
  assert.equal(r('A music player', { kind: 'app' }).keep, true);
  assert.equal(prefilter({ name: 'x', description: '', category: 'Networking & Servers', sources: ['pldmgr'] }).keep, true);
});

test('rules: define/htons/url/readme', () => {
  const code = scanText('#define HTTP_PORT 9091\nx.sin_port = htons(1986);\nlisten(s, 5);', 'a.c', 'code');
  assert.deepEqual(code.map((r) => [r.port, r.rule]), [[9091, 'define-port'], [1986, 'htons']]);
  assert.ok(code.every((r) => r.server_file));
  const md = scanText('Open http://<PS5-IP>:12800 in a browser\nFTP on port 1337', 'README.md', 'readme');
  assert.deepEqual(md.map((r) => r.port).sort(), [12800, 1337].sort());
  assert.equal(md.find((r) => r.port === 1337).svc, 'ftp');
  assert.equal(scanText('resolution 1920 port = 1080', 'b.c', 'code').length, 0);
  assert.equal(isPort(65535), false);
  assert.equal(scanText('constexpr size_t kExportCount = 2566;', 'c.cc', 'code').length, 0);
  assert.equal(scanText('static int kHttpPort = 8090;', 'c.cc', 'code')[0].port, 8090);
});

test('confidence: README+code high, code only medium, strings low', () => {
  const c = { where: 'code', server_file: true, strength: 3, file: 'a.c:1' };
  const m = { where: 'readme', strength: 2, file: 'README.md:1' };
  const s = { where: 'strings', strength: 1, file: 'artifact:x:1' };
  assert.equal(portConfidence([c, m]), 'high');
  assert.equal(portConfidence([c]), 'medium');
  assert.equal(portConfidence([m]), 'medium');
  assert.equal(portConfidence([s]), 'low');
});

test('summarize: loader ports ignored, artifact capped, classes', () => {
  const rows = [
    { port: 9021, proto: 'tcp', svc: 'tcp', where: 'readme', strength: 2, file: 'README.md:1' },
    { port: 8080, proto: 'tcp', svc: 'http', where: 'code', server_file: true, strength: 3, file: 'a.c:1' },
    { port: 8080, proto: 'tcp', svc: 'http', where: 'readme', strength: 2, file: 'README.md:2' },
  ];
  const s = summarize(rows, { hasServerApi: true });
  assert.equal(s.cls, 'service');
  assert.deepEqual(s.ports.map((p) => [p.port, p.confidence, p.kind]), [[8080, 'high', 'http']]);
  assert.equal(summarize(rows, { hasServerApi: true, fromArtifact: true }).ports[0].confidence, 'medium');
  assert.equal(summarize([], { hasServerApi: true }).cls, 'ambiguous');
  assert.equal(summarize([], {}).cls, 'none');
});

test('gh: parseInclude, ETag reuse, retry on 429', async () => {
  const p = parseInclude('HTTP/2.0 200 OK\nEtag: "abc"\n\n{"a":1}');
  assert.equal(p.status, 200); assert.equal(p.headers.etag, '"abc"'); assert.equal(p.body, '{"a":1}');
  const calls = [];
  const answers = ['HTTP/2.0 429 Too Many\nRetry-After: 0\n\n', 'HTTP/2.0 200 OK\nEtag: "e1"\n\n{"v":2}', 'HTTP/2.0 304 Not Modified\n\n'];
  const exec = async (cmd, args) => { calls.push(args); const out = answers.shift(); if (/ 200 /.test(out)) return { stdout: out }; const e = new Error('x'); e.stdout = out; throw e; };
  const gh = new GhClient({ cache: new Cache(null), minIntervalMs: 0, exec });
  assert.deepEqual(await gh.get('repos/a/b'), { v: 2 });
  assert.deepEqual(await gh.get('repos/a/b'), { v: 2 });
  assert.ok(calls[2].includes('If-None-Match: "e1"'));
});

test('cache key uses titleid+version+sha256', () => {
  assert.equal(scanKey({ titleid: 'X', version: '1', sha256: 'ab' }), 'scan:v3:X|1|ab');
});

test('titleid collisions', () => {
  const r = collisions('DASH10000', ['PPSA97979', 'DASH00001']);
  assert.equal(r.ok, true); assert.deepEqual(r.same_prefix, ['DASH00001']);
  assert.equal(collisions('PPSA97979', ['PPSA97979']).ok, false);
  assert.equal(collisions('PPSA12345', []).ok, false);
});

test('shards and verdicts', () => {
  const items = Array.from({ length: 40 }, (_, i) => ({ rec: { titleid: `T${i}`, name: 'n' }, summary: { reasons: [], ports: [] }, rows: [] }));
  const sh = makeShards(items);
  assert.equal(sh.length, 3); assert.equal(sh[0].records.length, 18);
  assert.ok(LLM_OUTPUT_SCHEMA.properties.verdicts);
  const ov = verdictsToOverrides([{ verdicts: [{ key: 'A', service: true, ports: [{ port: 8080, proto: 'tcp' }], confidence: 'low', reason: 'r' }] },
    { verdicts: [{ key: 'A', service: true, ports: [{ port: 8081, proto: 'tcp' }], confidence: 'high', reason: 'r2' }, { key: 'B', service: false, reason: 'client' }] }]);
  assert.equal(ov.A.ports[0].port, 8081); assert.equal(ov.B.drop, true);
});

test('source adapters map fields', () => {
  const ps = prosperoFrom([{ titleid: 'ABCD00001', name: 'N', source_repo: 'https://github.com/a/b', version: '1' }],
    { apps: [{ titleid: 'ABCD00001', status: 'available', icon_small: 'i.png' }] });
  assert.equal(ps[0].icon_url, 'i.png'); assert.equal(ps[0].extra.status, 'available');
  const pm = pmFrom([{ name: 'FTP Srv', source: 'https://github.com/o/r/releases', checksum: 'aa' }]);
  assert.equal(pm[0].pm_id, 'ftp-srv'); assert.equal(pm[0].source_repo, 'https://github.com/o/r');
});

test('fingerprint: titles, process names', () => {
  assert.equal(cleanTitle('Kraken Mount v__VERSION__'), 'Kraken Mount');
  assert.equal(cleanTitle('PrefBar &mdash; Control Center'), 'PrefBar — Control Center');
  assert.equal(cleanTitle('Payload Manager v%s by PLK'), 'Payload Manager');
  for (const g of ['404 Not Found', 'Index', 'Settings', '{{title}}', '%s']) assert.equal(cleanTitle(g), '');
  assert.deepEqual(extractTitles('a\n<title>HearBridge</title>', 'src/web/index.html'), [{ title: 'HearBridge', file: 'src/web/index.html:2' }]);
  assert.deepEqual(extractTitles('<title>HearBridge docs</title>', 'docs/index.html'), []);
  assert.deepEqual(extractTitles('/data/<TITLEID>/logs */ x', 'a.c'), []);
  assert.equal(pickProcess([{ name: 'bf-pkg-source' }, { name: 'bfpilot.elf' }], { name: 'BFpilot' }), '^bfpilot');
  const defs = {}; extractNameDefs('#define PROC_NAME "kraken-mount.elf"', defs);
  const p = extractProcs('syscall(SYS_thr_set_name, -1L, PROC_NAME);', 'ps5/entry.c');
  assert.equal(defs[p[0].ref], 'kraken-mount.elf');
  assert.equal(pickProcess([{ name: 'kraken-mount.elf' }], {}), '^kraken-mount');
  assert.equal(pickProcess([], { artifact_url: 'https://x/y/PrefBar_v1.2.elf' }), '^PrefBar');
  assert.equal(pickProcess([{ name: 'payload.elf' }], {}), null);
  assert.ok(titleNamesApp('ShadowMount+ Library', { name: 'ShadowMountPlus', repo: 'drakmor/shadowmountplus' }));
  assert.ok(titleNamesApp('PS5 Web File Manager', { name: 'PS5 Web File Manager', repo: 'o/ps5-web-file-manager' }));
  assert.equal(titleRe('PrefBar — Control Center'), '^PrefBar');
  assert.equal(titleRe('ShadowMount+ Library'), '^ShadowMount\\+ Library');
});

test('forks with the same port and title are one signature; shared titles are not strong', () => {
  const mk = (id, port, t, extra = {}) => ({ id, ports: [{ port }], source: id, match: { titles: [t], title_strong: true }, ...extra });
  const out = mergeForks([mk('fork', 8097, '^Kraken'), mk('orig', 8097, '^kraken', { pm_id: 'k' }), mk('else', 9000, '^Kraken')], (s) => (s.pm_id ? 1 : 0));
  assert.deepEqual(out.map((s) => s.id), ['orig', 'else']);
  assert.deepEqual(out[0].aliases, ['fork']);
  assert.ok(out.every((s) => s.match.title_strong === false));
  assert.equal(proof(out[0]), 'title'); assert.equal(proof({ match: { http: { path: '/' } } }), null);
});

test('github and ps5elfs adapters', () => {
  const r = (name, description, stargazers_count = 10, x = {}) => ({ name, full_name: `o/${name}`, description, stargazers_count, ...x });
  const l = ghFrom([r('ps5-x', 'PS5 payload with a web UI')].filter((x) => ghAccept(x)));
  assert.equal(l[0].source_repo, 'https://github.com/o/ps5-x');
  assert.ok(!ghAccept(r('ps5-y', 'Windows desktop tool for PS5 payloads'))); assert.ok(!ghAccept(r('ps5-z', 'PS5 payload', 0)));
  const k = elfsFrom([{ id: 'kraken', name: 'Kraken Mount', ports: [8097], match: 'kraken', repo: 'quer3q/kraken-mount' }, { id: 'x' }]);
  assert.equal(k.length, 1); assert.deepEqual(k[0].extra.known_ports, [8097]);
});
