// SPDX-License-Identifier: GPL-3.0-or-later
// M4 UI test (Payload Manager buttons, customisation, move mode, icon picker): the built bundle (web/dist) in jsdom against the mock server. jsdom has no EventSource, so this also
// covers the polling fallback. Layout is stubbed (jsdom has none): tiles in a 3-column grid, header buttons on top.
import test from 'node:test';
import assert from 'node:assert/strict';
import { JSDOM } from 'jsdom';
import { ensureDist } from './helpers.mjs';
import { startMock } from './mock-server.mjs';

const dist = ensureDist();
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
async function until(fn, ms = 3000) {
  const t0 = Date.now();
  for (;;) { const v = fn(); if (v) return v; if (Date.now() - t0 > ms) throw new Error('timeout waiting for UI'); await wait(20); }
}

async function open(mock, ua) {
  const dom = await JSDOM.fromURL(`http://127.0.0.1:${mock.port}/`, {
    runScripts: 'dangerously', resources: 'usable', pretendToBeVisual: true,
    beforeParse(w) {
      Object.defineProperty(w.navigator, 'userAgent', { value: ua || 'Mozilla/5.0 (PlayStation; PlayStation 5/12.60) AppleWebKit/605.1.15' });
      w.open = (u) => { w.__opened = u; };
      w.HTMLElement.prototype.scrollIntoView = function () {};
      w.HTMLElement.prototype.getBoundingClientRect = function () {
        const tiles = Array.from(w.document.querySelectorAll('[data-tile]'));
        const ti = tiles.indexOf(this);
        if (ti >= 0) return { left: (ti % 3) * 200, top: 100 + Math.floor(ti / 3) * 120, width: 190, height: 110, right: 0, bottom: 0 };
        const all = Array.from(w.document.querySelectorAll('[data-nav]'));
        const i = all.indexOf(this);
        if (this.closest('.modal')) return { left: 100, top: 50 + i * 50, width: 300, height: 40, right: 0, bottom: 0 };
        return { left: 300 + i * 120, top: 0, width: 100, height: 40, right: 0, bottom: 0 };
      };
      w.HTMLElement.prototype.getClientRects = function () { return [this.getBoundingClientRect()]; };
    },
  });
  const w = dom.window;
  await new Promise((r) => (w.document.readyState === 'complete' ? r() : w.addEventListener('load', r)));
  await until(() => w.document.querySelectorAll('[data-tile]').length || w.document.querySelector('.empty'));
  return w;
}
const key = (w, k, code) => w.document.dispatchEvent(new w.KeyboardEvent('keydown', { key: k, keyCode: code || 0, bubbles: true }));


const btnText = (d, txt, scope) => Array.from((scope || d).querySelectorAll('button')).find((b) => b.textContent.trim() === txt);

test('PM: launch / stop only where the server allows; no versions; PM icon; stop asks first', async () => {
  const mock = await startMock({ scenario: 'pm' });
  const w = await open(mock); const d = w.document;
  assert.ok(d.querySelector('[data-act="launch"][data-for="man:u3"]'), 'launch on offline installed tile');
  assert.equal(d.querySelector('[data-act="update"]'), null, 'no update button');
  assert.equal(d.querySelector('.badge'), null, 'no version badge');
  assert.equal(d.querySelector('[data-act="launch"][data-for="sig:transmission"]'), null, 'no launch on the running tile');
  assert.ok(d.querySelector('[data-act="stop"][data-for="sig:transmission"]'), 'stop on the running payload');
  assert.ok(d.querySelector('[data-tile="man:u3"] .tile-icon.has-glyph svg'), 'explicit glyph icon');
  assert.equal(d.querySelector('[data-tile="sig:transmission"] .tile-icon img').getAttribute('src'), '/icon/pm/k1.png', 'icon from Payload Manager');
  d.querySelector('[data-act="launch"][data-for="man:u3"]').click();
  await until(() => mock.state.log.some((x) => x.m === 'POST launch' && x.id === 'man:u3'));
  await until(() => /Launching/.test((d.getElementById('toast') || {}).textContent || ''));
  d.querySelector('[data-act="stop"][data-for="sig:transmission"]').click();
  await until(() => d.querySelector('.modal'));
  assert.equal(mock.state.log.some((x) => x.m === 'POST stop'), false, 'nothing before the confirmation');
  btnText(d, 'Stop', d.querySelector('.modal')).click();
  await until(() => mock.state.log.some((x) => x.m === 'POST stop' && x.id === 'sig:transmission'));
  await until(() => /stopped/.test((d.getElementById('toast') || {}).textContent || ''));
  mock.close();
});

test('icon source: builtin setting shows glyphs instead of PM icons; per tile "pm" wins', async () => {
  const mock = await startMock({ scenario: 'pm' });
  mock.state.settings.icon_source = 'builtin';
  const w = await open(mock); const d = w.document;
  assert.equal(d.querySelector('[data-tile="sig:transmission"] .tile-icon img'), null);
  mock.close();
  const m2 = await startMock({ scenario: 'pm' });
  m2.state.settings.icon_source = 'builtin'; m2.state.tiles[1].icon = 'pm';
  const w2 = await open(m2);
  assert.equal(w2.document.querySelector('[data-tile="sig:transmission"] .tile-icon img').getAttribute('src'), '/icon/pm/k1.png');
  m2.close();
});

test('PM: API off -> one line in About, no launch/stop buttons, no card; tiles open at host_ip', async () => {
  const mock = await startMock({ scenario: 'pmoff' });
  mock.state.server.host_ip = '192.168.1.50';
  const w = await open(mock, 'Mozilla/5.0 (X11; Linux x86_64) Chrome/131'); const d = w.document;
  assert.equal(d.querySelector('[data-act="launch"],[data-act="stop"]'), null);
  d.querySelector('[data-tile="sig:transmission"]').click();
  assert.equal(w.__opened, 'http://192.168.1.50:9091/');
  w.location.hash = '#/settings';
  await until(() => d.getElementById('pm-state'));
  assert.match(d.getElementById('pm-state').textContent, /turn on the API/);
  assert.equal(d.getElementById('card-pm'), null);
  mock.close();
});

test('background: pattern, own picture with dim stepper, tile opacity are saved and applied', async () => {
  const mock = await startMock();
  mock.state.media.backgrounds.push({ name: 'b1.jpg', url: '/bg/u/b1.jpg' });
  const w = await open(mock); const d = w.document;
  w.location.hash = '#/settings';
  await until(() => d.getElementById('card-bg'));
  assert.equal(btnText(d, 'Photos', d.getElementById('card-bg')), undefined, 'no photo tab');
  btnText(d, 'My pictures', d.getElementById('card-bg')).click();
  await until(() => d.querySelector('.bg-thumb[data-bg-value="b1.jpg"]'));
  d.querySelector('.bg-thumb[data-bg-value="b1.jpg"]').click();
  await until(() => mock.state.settings.background.kind === 'upload');
  await until(() => /\/bg\/u\/b1\.jpg/.test(d.querySelector('#bg .bg-img').getAttribute('style') || ''));
  assert.equal(d.documentElement.getAttribute('data-bg'), 'upload');
  await until(() => d.getElementById('st-dim'));
  d.querySelectorAll('#st-dim .step')[1].click();                       // + 10 %
  await until(() => Math.abs(mock.state.settings.background.dim - 0.5) < 0.001);
  assert.equal(mock.state.settings.background.kind, 'upload', 'partial update keeps the picture');
  d.querySelectorAll('#st-alpha .step')[0].click();
  await until(() => mock.state.settings.tile_alpha === 80);
  btnText(d, 'Patterns', d.getElementById('card-bg')).click();
  await until(() => d.querySelector('.bg-thumb[data-bg-value="hex"]'));
  d.querySelector('.bg-thumb[data-bg-value="hex"]').click();
  await until(() => mock.state.settings.background.kind === 'pattern');
  mock.close();
});

test('move mode: tile menu -> Move, arrow right, Enter saves the order in one request, Escape puts it back', async () => {
  const mock = await startMock();
  const w = await open(mock); const d = w.document;
  d.querySelector('[data-tile="man:u1"]').focus();
  key(w, 'F2', 113);
  await until(() => d.querySelector('.modal'));
  btnText(d, 'Move', d.querySelector('.modal')).click();
  await until(() => d.querySelector('[data-tile="man:u1"][data-moving="1"]'));
  key(w, 'ArrowRight', 39);
  await until(() => d.querySelectorAll('[data-tile]')[1].getAttribute('data-tile') === 'man:u1');
  key(w, 'Enter', 13);
  await until(() => mock.state.log.some((x) => x.m === 'PUT layout'));
  const put = mock.state.log.find((x) => x.m === 'PUT layout').b;
  const ord = Object.fromEntries(put.tiles.map((t) => [t.id, t.order]));
  assert.ok(ord['man:u2'] < ord['man:u1'] && ord['man:u1'] < ord['man:u3'], JSON.stringify(ord));
  assert.equal(d.querySelector('[data-moving="1"]'), null);
  // Circle: nothing is saved, the old order comes back; the bar buttons do the same as the arrows
  await until(() => d.querySelectorAll('[data-tile]')[0].getAttribute('data-tile') === 'man:u2');
  d.querySelector('[data-act="more"][data-for="man:u2"]').click();
  await until(() => d.querySelector('.modal'));
  btnText(d, 'Move', d.querySelector('.modal')).click();
  await until(() => d.querySelector('[data-move-bar]'));
  d.dispatchEvent(new w.Event('touchstart', { bubbles: true }));       // pointer mode
  d.querySelector('[data-move="right"]').click();
  assert.equal(d.querySelectorAll('[data-tile]')[1].getAttribute('data-tile'), 'man:u2');
  key(w, 'Escape', 27);
  assert.equal(d.querySelectorAll('[data-tile]')[0].getAttribute('data-tile'), 'man:u2');
  assert.equal(d.querySelector('[data-move-bar]'), null);
  assert.equal(mock.state.log.filter((x) => x.m === 'PUT layout').length, 1);
  mock.close();
});

test('PS5 Cross (a click, no key event) finishes move mode instead of opening the tile', async () => {
  const mock = await startMock();
  const w = await open(mock); const d = w.document;
  let opened = 0; w.open = () => { opened++; return null; };
  d.querySelector('[data-tile="man:u1"]').focus();
  key(w, 'F2', 113);
  await until(() => d.querySelector('.modal'));
  btnText(d, 'Move', d.querySelector('.modal')).click();
  await until(() => d.querySelector('[data-tile="man:u1"][data-moving="1"]'));
  key(w, 'ArrowRight', 39);
  await until(() => d.querySelectorAll('[data-tile]')[1].getAttribute('data-tile') === 'man:u1');
  const hash0 = w.location.hash;
  d.activeElement.click();                       /* what the console sends for Cross */
  await until(() => mock.state.log.some((x) => x.m === 'PUT layout'));
  assert.equal(d.querySelector('[data-moving="1"]'), null);
  assert.equal(opened, 0, 'tile link not opened');
  assert.equal(w.location.hash, hash0, 'no navigation');
  mock.close();
});

test('icon picker in the tile editor; groups card adds a group', async () => {
  const mock = await startMock();
  const w = await open(mock); const d = w.document;
  d.querySelector('[data-act="more"][data-for="man:u2"]').click();
  await until(() => d.querySelector('.modal'));
  btnText(d, 'Edit', d.querySelector('.modal')).click();
  await until(() => d.getElementById('tile-icon'));
  d.getElementById('tile-icon').click();
  await until(() => d.querySelector('.icon-cell[title="gamepad"]'));
  d.querySelector('.icon-cell[title="gamepad"]').click();
  await until(() => d.querySelectorAll('.modal').length === 1);
  btnText(d, 'Save', d.querySelector('.modal')).click();
  await until(() => mock.state.log.some((x) => x.m === 'PATCH' && x.b.icon === 'glyph:gamepad'));
  key(w, 'Escape', 27);
  w.location.hash = '#/settings';
  await until(() => d.getElementById('group-add'));
  d.getElementById('group-add').click();
  await until(() => d.querySelector('.modal input'));
  d.querySelector('.modal input').value = 'Media';
  btnText(d, 'Save', d.querySelector('.modal')).click();
  await until(() => mock.state.groups.length === 1 && mock.state.groups[0].name.en === 'Media');
  mock.close();
});
