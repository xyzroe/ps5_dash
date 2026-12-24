// SPDX-License-Identifier: GPL-3.0-or-later
import test from 'node:test';
import assert from 'node:assert/strict';
import { loadUnits } from './helpers.mjs';
import { makeState } from './mock-server.mjs';
import fs from 'node:fs';
const RU = JSON.parse(fs.readFileSync(new URL('../locales/ru.json', import.meta.url), 'utf8')); // Russian UI text is not repeated in tests: expected strings come from the locale

const U = await loadUnits();
const R = (left, top, width = 100, height = 60) => ({ left, top, width, height });

test('spatial nav: grid neighbours', () => {
  // 3x2 grid, focus on the middle of the first row
  const from = R(120, 0);
  const cands = [R(0, 0), R(240, 0), R(0, 80), R(120, 80), R(240, 80)];
  assert.equal(U.pickNext(from, cands, 'left'), 0);
  assert.equal(U.pickNext(from, cands, 'right'), 1);
  assert.equal(U.pickNext(from, cands, 'down'), 3);
  assert.equal(U.pickNext(from, cands, 'up'), -1);
});

test('spatial nav: prefers the same row over a closer diagonal', () => {
  const from = R(0, 100);
  const cands = [R(130, 30, 100, 40), R(400, 100)];   // diagonal close, same row far
  assert.equal(U.pickNext(from, cands, 'right'), 1);
});

test('spatial nav: header to grid goes to the nearest column', () => {
  const from = R(900, 0, 80, 40);
  const cands = [R(0, 100, 190, 110), R(200, 100, 190, 110), R(800, 100, 190, 110)];
  assert.equal(U.pickNext(from, cands, 'down'), 2);
});

test('reducer: patch replaces tiles by id and keeps the rest', () => {
  const s = makeState();
  const t2 = { ...s.tiles[1], state: 'offline' };
  const n = U.applyPatch(s, { etag: 'W/"s9-c1"', tiles: [t2] });
  assert.equal(n.tiles[1].state, 'offline');
  assert.equal(n.tiles[0], s.tiles[0]);
  assert.equal(n.etag, 'W/"s9-c1"');
  assert.equal(s.tiles[1].state, 'online', 'input state not mutated');
});

test('visibleTiles: hidden never, offline only with show_offline, sorted by order', () => {
  const s = makeState();
  s.tiles[0].order = 5; s.tiles[1].hidden = true;
  assert.deepEqual(U.visibleTiles(s).map((t) => t.id), ['man:u3', 'man:u1']);
  s.settings.show_offline = false;
  assert.deepEqual(U.visibleTiles(s).map((t) => t.id), ['man:u1']);
});

test('{host} substitution', () => {
  assert.equal(U.resolveUrl('http://{host}:8080/{host}', '10.0.0.5'), 'http://10.0.0.5:8080/10.0.0.5');
});

test('i18n: plural rules and fallbacks', () => {
  assert.deepEqual([1, 2, 5, 11, 21, 22, 25, 111].map((n) => U.pluralForm('ru', n)), ['one', 'few', 'many', 'many', 'one', 'few', 'many', 'many']);
  U.setLang('ru');
  assert.equal(U.t('scan.found_new', { n: 3 }), RU['scan.found_new'].replace('{n}', '3'));
  assert.equal(U.t('no.such.key'), 'no.such.key');
  assert.equal(U.pickName({ en: 'A', ru: 'A-ru' }, 'x'), 'A-ru');
  assert.equal(U.pickName({ de: 'C' }, 'x'), 'C');
  U.setLang('en');
  assert.equal(U.t('disc.unknown', { port: 7 }), 'Service :7');
  assert.equal(U.resolveLang('auto', 'ru-RU'), 'ru');
  assert.equal(U.resolveLang('auto', 'de-DE'), 'en');
  assert.equal(U.resolveLang('ru', 'en-US'), 'ru');
});

test('linkHost: always the console interface address; page host only without network', () => {
  assert.equal(U.linkHost('127.0.0.1', '192.168.1.50'), '192.168.1.50');
  assert.equal(U.linkHost('localhost', '192.168.1.50'), '192.168.1.50');
  assert.equal(U.linkHost('192.168.1.50', '10.0.0.1'), '10.0.0.1');
  assert.equal(U.linkHost('127.0.0.1', undefined), '127.0.0.1');
});

test('found services: with the other tiles; unrecognised ones apart; gone ones only while they can be launched', () => {
  const s = makeState('discovery');
  const vis = U.visibleTiles(s).map((t) => t.id);
  assert.deepEqual(vis, ['man:u1', 'man:u2', 'man:u3', 'sig:ftpsrv']);
  assert.deepEqual(U.unknownTiles(s).map((t) => t.id), ['unk:8123']);
  assert.equal(U.tileName(U.unknownTiles(s)[0]), 'Service :8123');
  const by = (id) => s.tiles.find((t) => t.id === id);
  by('sig:old').actions.launch = true;
  assert.ok(U.visibleTiles(s).some((t) => t.id === 'sig:old'));
  by('unk:8123').state = 'offline';
  assert.deepEqual(U.unknownTiles(s), [], 'an unrecognised service that stopped answering is not shown');
  by('sig:ftpsrv').hidden = true;
  assert.deepEqual(U.hiddenTiles(s).map((t) => t.id), ['sig:ftpsrv']);
});

test('order: stepMove swaps inside a group and joins the neighbour group at an edge', () => {
  const seq = [{ id: 'a', order: 0, groupId: null }, { id: 'b', order: 1, groupId: null }, { id: 'c', order: 0, groupId: 'g1' }];
  assert.deepEqual(U.stepMove(seq, 'a', 1).map((p) => p.id), ['b', 'a', 'c']);
  const x = U.stepMove(seq, 'b', 1);
  assert.deepEqual(x.map((p) => [p.id, p.groupId]), [['a', null], ['b', 'g1'], ['c', 'g1']]);
  assert.equal(U.stepMove(seq, 'a', -1), seq, 'no move past the start');
  const tiles = [{ id: 't1', order: 5, groupId: 'g2' }, { id: 't2', order: 1, groupId: null }, { id: 't3', order: 0, groupId: 'g1' }, { id: 't4', order: 0, groupId: 'gone' }];
  const groups = [{ id: 'g2', order: 1 }, { id: 'g1', order: 0 }];
  assert.deepEqual(U.sequence(tiles, groups).map((p) => p.id), ['t4', 't2', 't3', 't1']);
});

test('backgrounds: urls only for valid values; icons map by keyword', () => {
  assert.equal(U.bgUrl({ kind: 'builtin', value: 'bokeh' }), '', 'built-in photos are gone');
  assert.equal(U.bgUrl({ kind: 'pattern', value: 'hex' }), '/bg/p/hex.svg');
  assert.equal(U.bgUrl({ kind: 'upload', value: 'b3.png' }), '/bg/u/b3.png');
  assert.equal(U.bgUrl({ kind: 'upload', value: '../x.png' }), '');
  assert.equal(U.bgUrl({ kind: 'builtin', value: 'a)b' }), '');
  assert.match(U.bgStyle({ kind: 'upload', value: 'b1.jpg', fit: 'contain' }), /background-size:contain/);
  assert.equal(U.bgStyle({ kind: 'color', value: '#112233' }), 'background-color:#112233');
  assert.equal(U.glyphFor('ftpsrv'), 'folder');
  assert.equal(U.glyphFor('transmission'), 'download');
  assert.equal(U.glyphFor('zzz'), null);
});

test('pattern scale: clamped to 50..300 in steps of 10, applied to the intrinsic size', () => {
  assert.equal(U.clampScale(undefined), 100);
  assert.equal(U.clampScale(20), 50);
  assert.equal(U.clampScale(999), 300);
  assert.equal(U.clampScale(147), 150);
  assert.match(U.bgStyle({ kind: 'pattern', value: 'hex', scale: 200 }, { w: 56, h: 56 }), /background-size:112px 112px/);
  assert.match(U.bgStyle({ kind: 'pattern', value: 'hex', scale: 50 }, { w: 24, h: 40 }), /background-size:12px 20px/);
  assert.match(U.bgStyle({ kind: 'pattern', value: 'hex' }, null), /background-size:auto/);
});

test('header colour: WCAG contrast picks readable text on light and dark backgrounds', () => {
  assert.deepEqual(U.parseHex('#ff8000'), [255, 128, 0]);
  assert.equal(U.parseHex('red'), null);
  assert.ok(Math.abs(U.contrast([255, 255, 255], [0, 0, 0]) - 21) < 0.01);
  assert.ok(Math.abs(U.luminance([255, 255, 255]) - 1) < 1e-9);
  for (const bg of [[255, 255, 255], [243, 245, 249], [233, 237, 243], [246, 239, 228], [245, 196, 0]]) {
    const c = U.autoHeaderColor(bg);
    assert.equal(c, '#111418', 'dark text on ' + bg);
    assert.ok(U.contrast(U.parseHex(c), bg) >= 4.5, 'AA contrast on ' + bg);
  }
  for (const bg of [[0, 0, 0], [15, 17, 21], [16, 24, 38], [42, 20, 20], [79, 140, 255].map((v) => Math.round(v * 0.5))]) {
    const c = U.autoHeaderColor(bg);
    assert.equal(c, '#ffffff', 'light text on ' + bg);
    assert.ok(U.contrast(U.parseHex(c), bg) >= 4.5, 'AA contrast on ' + bg);
  }
  const s = (bg, theme) => ({ theme: theme || 'dark', background: bg });
  assert.deepEqual(U.effectiveBg(s({ kind: 'color', value: '#e9edf3' }), 'dark'), [233, 237, 243]);
  assert.deepEqual(U.effectiveBg(s({ kind: 'color', value: '' }), 'light'), [243, 245, 249], 'theme default');
  assert.deepEqual(U.effectiveBg(s({ kind: 'pattern', value: 'dots' }), 'dark'), [15, 17, 21], 'pattern sits on the theme background');
  assert.equal(U.effectiveBg(s({ kind: 'upload', value: 'b1.jpg', dim: 0.4 }), 'dark'), null, 'own picture: unknown until sampled');
});

test('export file names: what the server accepts', () => {
  for (const ok of ['ps5-dash-config.json', 'a.json', 'x_1.backup.json']) assert.equal(U.exportNameOk(ok), true, ok);
  for (const bad of ['', '.json', '.hidden.json', '../a.json', 'a/b.json', 'a.txt', 'a b.json', 'a..json']) assert.equal(U.exportNameOk(bad), false, bad);
});

test('tile url parts: port + path only, scheme/host kept', () => {
  assert.deepEqual(U.splitUrl('http://{host}:8080/x/y'), { scheme: 'http', host: '{host}', port: 8080, path: '/x/y' });
  assert.deepEqual(U.splitUrl('ftp://{host}:2121/'), { scheme: 'ftp', host: '{host}', port: 2121, path: '/' });
  assert.deepEqual(U.splitUrl('https://{host}:8443'), { scheme: 'https', host: '{host}', port: 8443, path: '/' });
  assert.equal(U.splitUrl('').port, null);
  assert.equal(U.buildUrl('http', '{host}', 9091, 'transmission/web/'), 'http://{host}:9091/transmission/web/');
  assert.equal(U.buildUrl('https', '{host}', 8443, '/'), 'https://{host}:8443/');
});

test('console picker rows: roots, up, folders, files, size limit', () => {
  assert.deepEqual(U.pickerRows({ roots: [{ path: '/data' }] }, 100).map((r) => [r.kind, r.path]), [['root', '/data']]);
  const rows = U.pickerRows({ path: '/mnt/usb0/Pics', parent: '/mnt/usb0', entries: [{ name: 'sub', dir: true }, { name: 'a.jpg', size: 50 }, { name: 'b.png', size: 500 }] }, 100);
  assert.deepEqual(rows.map((r) => [r.kind, r.path, !!r.tooBig]), [['up', '/mnt/usb0', false], ['dir', '/mnt/usb0/Pics/sub', false],
    ['file', '/mnt/usb0/Pics/a.jpg', false], ['file', '/mnt/usb0/Pics/b.png', true]]);
  assert.equal(U.pickerRows({ path: '/data', parent: '', entries: [] }, 1)[0].path, '', 'up from a root -> disk list');
  assert.equal(U.fmtSize(512), '512 B');
  assert.equal(U.fmtSize(4096), '4 KB');
  assert.equal(U.fmtSize(4.5 * 1048576), '4.5 MB');
});

test('PS5 key map (probe S4, 12.60): key/keyCode, code is ignored', () => {
  const k = (key, keyCode) => U.keyAction({ key, keyCode, code: 'Unidentified' });
  assert.equal(k('ArrowUp', 38), 'up'); assert.equal(k(undefined, 40), 'down');
  assert.equal(k('ArrowLeft', 37), 'left'); assert.equal(k('', 39), 'right');
  assert.equal(k('Escape', 27), 'back'); assert.equal(k(undefined, 27), 'back');
  assert.equal(k('F2', 113), 'menu'); assert.equal(k('F3', 114), null, 'Options/F3 stays with the browser (ux3)');
  assert.equal(k('F5', 116), 'prev'); assert.equal(k('F6', 117), 'next');
  assert.equal(k('F7', 118), 'l2'); assert.equal(k('F8', 119), 'r2');
  assert.equal(k('Enter', 13), 'ok');
  assert.equal(k('a', 65), null);
});

test('order: layoutChanges pins only moved tiles, found services stay ordered by port (1000 + port)', () => {
  const cur = {};
  const put = (id, order, groupId = null) => { cur[id] = { id, order, groupId }; };
  put('m1', 0); put('m2', 1); put('d80', 1080); put('d2121', 3121); put('d8080', 9080);
  const ids = (a) => a.map((p) => [p.id, p.order]);
  const seqOf = (list, groupId = null) => list.map((id) => ({ id, order: 0, groupId }));
  // move m1 to the end: only m1 is saved, after the last found service
  assert.deepEqual(ids(U.layoutChanges(seqOf(['m2', 'd80', 'd2121', 'd8080', 'm1']), cur)), [['m1', 9090]]);
  // move the found 8080 between m1 and m2? no gap -> the group is renumbered, everything is pinned
  assert.equal(U.layoutChanges(seqOf(['m1', 'd8080', 'm2', 'd80', 'd2121']), cur).length, 4);
  // move 8080 before 2121: only 8080 is pinned, inside the gap 1080..3121; 80 and 2121 stay automatic
  const c = U.layoutChanges(seqOf(['m1', 'm2', 'd80', 'd8080', 'd2121']), cur);
  assert.deepEqual(c.map((p) => p.id), ['d8080']);
  assert.ok(c[0].order > 1080 && c[0].order < 3121);
  // a later found service on port 1900 (order 2900) is then placed by port among the automatic ones
  const tiles = Object.keys(cur).map((id) => ({ id, order: cur[id].order, groupId: null, hidden: false, kind: 'service', state: 'online', actions: {} }));
  tiles.find((t) => t.id === 'd8080').order = c[0].order;
  tiles.push({ id: 'd1900', order: 2900, groupId: null, hidden: false, kind: 'service', state: 'online', actions: {} });
  assert.deepEqual(U.sequence(tiles, []).map((p) => p.id), ['m1', 'm2', 'd80', 'd8080', 'd1900', 'd2121']);
  // nothing moved: nothing to save; joining a group sends that tile only
  assert.deepEqual(U.layoutChanges(seqOf(['m1', 'm2', 'd80', 'd2121', 'd8080']), cur), []);
  const g = U.layoutChanges(seqOf(['m1', 'm2', 'd80', 'd2121']).concat(seqOf(['d8080'], 'g1')), cur);
  assert.deepEqual(g, [{ id: 'd8080', order: 9, groupId: 'g1' }]);
});
