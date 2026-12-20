// SPDX-License-Identifier: GPL-3.0-or-later
import test from 'node:test';
import assert from 'node:assert/strict';
import { loadUnits } from './helpers.mjs';
import { makeState } from './mock-server.mjs';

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
  assert.deepEqual(U.countByState(s.tiles), { online: 2, offline: 1 });
});

test('{host} substitution', () => {
  assert.equal(U.resolveUrl('http://{host}:8080/{host}', '10.0.0.5'), 'http://10.0.0.5:8080/10.0.0.5');
});

test('i18n: plural rules and fallbacks', () => {
  assert.deepEqual([1, 2, 5, 11, 21, 22, 25, 111].map((n) => U.pluralForm('ru', n)), ['one', 'few', 'many', 'many', 'one', 'few', 'many', 'many']);
  U.setLang('ru');
  assert.equal(U.t('summary.online', { n: 3 }), '3 работают');
  assert.equal(U.t('summary.online', { n: 1 }), '1 работает');
  assert.equal(U.t('no.such.key'), 'no.such.key');
  assert.equal(U.pickName({ en: 'A', ru: 'Б' }, 'x'), 'Б');
  assert.equal(U.pickName({ de: 'C' }, 'x'), 'C');
  U.setLang('en');
  assert.equal(U.t('summary.online', { n: 2 }), '2 online');
  assert.equal(U.t('state.online_rtt', { ms: 7 }), 'Online · 7 ms');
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

test('discovered tiles: inactive ones only in the inactive group', () => {
  const s = makeState('discovery');
  const vis = U.visibleTiles(s).map((t) => t.id);
  assert.ok(vis.includes('unk:8123') && vis.includes('sig:ftpsrv') && !vis.includes('sig:old'));
  assert.deepEqual(U.inactiveTiles(s).map((t) => t.id), ['sig:old']);
  assert.ok(vis.indexOf('unk:8123') > vis.indexOf('man:u3'));   // found tiles after the config ones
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
  assert.equal(U.bgUrl({ kind: 'builtin', value: 'bokeh' }), '/bg/b/bokeh.jpg');
  assert.equal(U.bgUrl({ kind: 'pattern', value: 'hex' }), '/bg/p/hex.svg');
  assert.equal(U.bgUrl({ kind: 'upload', value: 'b3.png' }), '/bg/u/b3.png');
  assert.equal(U.bgUrl({ kind: 'upload', value: '../x.png' }), '');
  assert.equal(U.bgUrl({ kind: 'builtin', value: 'a)b' }), '');
  assert.match(U.bgStyle({ kind: 'builtin', value: 'bokeh', fit: 'contain' }), /background-size:contain/);
  assert.equal(U.bgStyle({ kind: 'color', value: '#112233' }), 'background-color:#112233');
  assert.equal(U.glyphFor('ftpsrv'), 'folder');
  assert.equal(U.glyphFor('transmission'), 'download');
  assert.equal(U.glyphFor('zzz'), null);
});

test('PS5 key map (probe S4, 12.60): key/keyCode, code is ignored', () => {
  const k = (key, keyCode) => U.keyAction({ key, keyCode, code: 'Unidentified' });
  assert.equal(k('ArrowUp', 38), 'up'); assert.equal(k(undefined, 40), 'down');
  assert.equal(k('ArrowLeft', 37), 'left'); assert.equal(k('', 39), 'right');
  assert.equal(k('Escape', 27), 'back'); assert.equal(k(undefined, 27), 'back');
  assert.equal(k('F2', 113), 'menu'); assert.equal(k('F3', 114), 'settings');
  assert.equal(k('F5', 116), 'prev'); assert.equal(k('F6', 117), 'next');
  assert.equal(k('F7', 118), 'l2'); assert.equal(k('F8', 119), 'r2');
  assert.equal(k('Enter', 13), 'ok');
  assert.equal(k('a', 65), null);
});
