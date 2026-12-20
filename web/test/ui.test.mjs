// SPDX-License-Identifier: GPL-3.0-or-later
// UI test: the built bundle (web/dist) in jsdom against the mock server. jsdom has no EventSource, so this also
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

test('renders tiles with status, summary and console class', async () => {
  const mock = await startMock();
  const w = await open(mock);
  const d = w.document;
  assert.equal(d.querySelectorAll('[data-tile]').length, 3);
  assert.equal(d.querySelector('[data-tile="man:u3"]').getAttribute('data-state'), 'offline');
  assert.match(d.querySelector('[data-tile="man:u1"] .tile-host').textContent, /192\.168\.1\.50:8084/);   // opened via loopback: links use host_ip
  assert.match(d.getElementById('summary').textContent, /2 online · 1 offline/);
  assert.ok(d.documentElement.className.includes('ps5-console'));
  assert.ok(d.activeElement && d.activeElement.hasAttribute('data-nav'), 'something is focused after load');
  w.close(); mock.close();
});

test('D-pad: arrows move focus over the grid, F2 menu traps focus, Escape restores it', async () => {
  const mock = await startMock();
  const w = await open(mock);
  const d = w.document;
  d.querySelector('[data-tile="man:u1"]').focus();
  key(w, 'ArrowRight', 39);
  assert.equal(d.activeElement.getAttribute('data-tile'), 'man:u2');
  key(w, 'ArrowLeft', 37);
  assert.equal(d.activeElement.getAttribute('data-tile'), 'man:u1');
  key(w, 'ArrowUp', 38);
  assert.ok(d.activeElement.closest('header'), 'up from the grid reaches the header');
  // F2 opens the tile menu with a focus trap; Escape closes it and focus returns
  d.querySelector('[data-tile="man:u2"]').focus();
  key(w, 'F2', 113);
  await until(() => d.querySelector('.modal'));
  await wait(10);
  assert.ok(d.activeElement.closest('.modal'), 'focus moved into the dialog');
  key(w, 'ArrowDown', 40);
  assert.ok(d.activeElement.closest('.modal'), 'focus trapped in the dialog');
  key(w, 'Escape', 27);
  assert.equal(d.querySelector('.modal'), null);
  assert.equal(d.activeElement.getAttribute('data-tile'), 'man:u2');
  w.close(); mock.close();
});

test('add, edit and delete a tile through the dialogs: port + path only, no address/TCP; client validation shown', async () => {
  const mock = await startMock({ scenario: 'pm' });
  const w = await open(mock, 'Mozilla/5.0 (iPhone) AppleWebKit/605.1.15');
  const d = w.document;
  const save = () => Array.from(d.querySelectorAll('.modal .btn')).find((b) => b.textContent === 'Save').click();
  d.getElementById('btn-add').click();
  await until(() => d.getElementById('tile-name'));
  assert.equal(d.querySelector('.modal input[type=url]'), null, 'no address field');
  assert.deepEqual(Array.from(d.querySelectorAll('[data-name="check"] .seg-item')).map((b) => b.getAttribute('data-value')), ['http', 'none'], 'no TCP option');
  assert.ok(d.getElementById('tile-group') && d.getElementById('tile-pm'), 'group and PM binding always shown');
  save();
  assert.equal(d.querySelector('.form-error').textContent, 'Enter a name', 'client-side validation');
  d.getElementById('tile-name').value = 'My NAS';
  save();
  assert.match(d.querySelector('.form-error').textContent, /port/);
  d.getElementById('tile-port').value = '7777';
  d.getElementById('tile-path').value = '/ui';
  // PM binding: chosen from the catalog, not typed
  d.getElementById('tile-pm').click();
  await until(() => d.querySelectorAll('.modal').length === 2 && /FTP server/.test(d.querySelectorAll('.modal')[1].textContent));
  Array.from(d.querySelectorAll('.modal')[1].querySelectorAll('.menu-item')).find((b) => /kstuff/.test(b.textContent)).click();
  await until(() => d.querySelectorAll('.modal').length === 1);
  assert.match(d.getElementById('tile-pm').textContent, /kstuff/);
  save();
  await until(() => d.querySelectorAll('[data-tile]').length === 4, 7000);
  const t = mock.state.tiles[3];
  assert.equal(t.name.en, 'My NAS'); assert.equal(t.url, 'http://{host}:7777/ui');
  assert.equal(d.querySelector('.modal'), null);
  // edit mode: buttons under the tiles (no icon over the tile), click on a tile opens the editor
  d.getElementById('btn-edit').click();
  assert.ok(d.querySelector('[data-act="edit"][data-for="man:u4"]'), 'edit button under the tile');
  assert.equal(d.querySelector('[data-tile="man:u4"] .tile-edit'), null, 'nothing drawn over the tile');
  d.querySelector('[data-tile="man:u4"]').click();
  await until(() => d.getElementById('tile-name'));
  assert.equal(d.getElementById('tile-port').value, '7777'); assert.equal(d.getElementById('tile-path').value, '/ui');
  d.getElementById('tile-name').value = 'NAS 2';
  save();
  await until(() => mock.state.tiles[3].name.en === 'NAS 2');
  const patch = mock.state.log.filter((x) => x.m === 'PATCH').pop().b;
  assert.equal('url' in patch, false, 'unchanged port/path are not sent');
  // delete with confirmation
  await until(() => !d.querySelector('.modal'));
  d.querySelector('[data-tile="man:u4"]').click();
  await until(() => d.querySelector('.modal'));
  Array.from(d.querySelectorAll('.modal .btn')).find((b) => b.textContent === 'Delete').click();
  await until(() => d.querySelectorAll('.modal').length === 2);
  Array.from(d.querySelectorAll('.modal')[1].querySelectorAll('.btn')).find((b) => b.textContent === 'Delete').click();
  await until(() => mock.state.tiles.length === 3);
  w.close(); mock.close();
});

test('pinned signature tile: edited directly, pin/unpin separate, no delete', async () => {
  const mock = await startMock({ scenario: 'pm' });
  const w = await open(mock); const d = w.document;
  d.getElementById('btn-edit').click();
  assert.ok(d.querySelector('[data-act="unpin"][data-for="man:u2"]'), 'unpin is its own button');
  d.querySelector('[data-tile="man:u2"]').click();
  await until(() => d.getElementById('tile-name'));
  assert.equal(Array.from(d.querySelectorAll('.modal .btn')).some((b) => b.textContent === 'Delete'), false);
  d.getElementById('tile-path').value = '/transmission/web/';
  Array.from(d.querySelectorAll('.modal .btn')).find((b) => b.textContent === 'Save').click();
  await until(() => mock.state.log.some((x) => x.m === 'PATCH' && x.id === 'man:u2' && x.b.url === 'http://{host}:9091/transmission/web/'));
  await until(() => !d.querySelector('.modal'));
  d.querySelector('[data-act="unpin"][data-for="man:u2"]').click();
  await until(() => !mock.state.tiles.some((x) => x.id === 'man:u2'));
  w.close(); mock.close();
});

test('settings: language switch to Russian re-renders, Escape goes home', async () => {
  const mock = await startMock({ scenario: 'empty' });
  const w = await open(mock);
  const d = w.document;
  assert.ok(d.querySelector('.empty'), 'empty state');
  w.location.hash = '#/settings';
  await until(() => d.querySelector('.settings'));
  d.querySelector('[data-name="lang"] [data-value="ru"]').click();
  await until(() => d.querySelector('.settings h2') && d.querySelector('.settings h2').textContent === 'Внешний вид', 7000);
  assert.equal(mock.state.settings.lang, 'ru');
  assert.equal(d.documentElement.getAttribute('lang'), 'ru');
  // Escape goes back home
  key(w, 'Escape', 27);
  await until(() => d.querySelector('.empty'));
  w.close(); mock.close();
});

test('SSE unavailable (flaky): polling mode is shown and state still updates', async () => {
  const mock = await startMock({ scenario: 'flaky' });
  const w = await open(mock);
  await until(() => w.document.getElementById('live').getAttribute('data-mode') === 'polling');
  mock.state.tiles[0].state = 'offline';
  mock.state.etag = 'W/"s99-c1"';
  await until(() => w.document.querySelector('[data-tile="man:u1"]').getAttribute('data-state') === 'offline', 7000);
  w.close(); mock.close();
});

test('M2: unknown/new found tiles, inactive group, scan button, pin + edit of a found tile, settings card', async () => {
  const mock = await startMock({ scenario: 'discovery' });
  try {
    const w = await open(mock);
    const d = w.document;
    const unk = d.querySelector('[data-tile="unk:8123"]');
    assert.ok(unk && /Unknown service :8123/.test(unk.textContent), 'unknown label');
    assert.ok(unk.querySelector('.badge-new'), 'new badge');
    assert.ok(!d.querySelector('[data-tile="sig:ftpsrv"] .badge-new'));
    assert.ok(/192\.168\.1\.50:8123/.test(unk.textContent), 'link host from host_ip when opened via loopback');
    assert.ok(d.querySelector('details.inactive [data-tile="sig:old"]'), 'inactive group');
    d.getElementById('btn-scan').click();
    await until(() => mock.state.scans === 1);
    assert.equal(mock.state.lastScanMode, 'quick');
    await until(() => /Scanning/.test(d.getElementById('btn-scan').textContent));
    d.getElementById('btn-edit').click();
    await until(() => d.querySelector('[data-act="pin"][data-for="unk:8123"]'));
    d.querySelector('[data-act="pin"][data-for="unk:8123"]').click();
    await until(() => mock.state.pinned && mock.state.pinned[0] === 'unk:8123');
    // editing a found tile pins it with the changes as overrides
    await until(() => d.querySelector('[data-tile="sig:ftpsrv"]'));
    d.querySelector('[data-tile="sig:ftpsrv"]').click();
    await until(() => d.getElementById('tile-name'));
    d.getElementById('tile-name').value = 'My FTP';
    Array.from(d.querySelectorAll('.modal .btn')).find((b) => b.textContent === 'Save').click();
    await until(() => mock.state.pinned.includes('sig:ftpsrv') && mock.state.log.some((x) => x.m === 'PATCH' && x.id === 'sig:ftpsrv' && x.b.name.en === 'My FTP'));
    w.location.hash = '#/settings';
    await until(() => d.getElementById('card-discovery'));
    assert.ok(/installed/.test(d.getElementById('shortcut-state').textContent) && /192\.168\.1\.50:10000/.test(d.getElementById('shortcut-state').textContent));
    d.getElementById('btn-shortcut').click();
    await until(() => mock.state.shortcutAction === 'reinstall');
    d.getElementById('btn-scan-full').click();
    await until(() => d.querySelector('.modal'));
    const ok = Array.from(d.querySelectorAll('.modal button')).find((b) => /Full scan/.test(b.textContent));
    ok.click();
    await until(() => mock.state.scans === 2 && mock.state.lastScanMode === 'full');
    w.close();
  } finally { mock.close(); }
});
