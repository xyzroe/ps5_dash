// SPDX-License-Identifier: GPL-3.0-or-later
import fs from 'node:fs';
const RUJ = JSON.parse(fs.readFileSync(new URL('../locales/ru.json', import.meta.url), 'utf8')); // Russian UI text is not repeated in tests: expected strings come from the locale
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

test('renders tiles with status and console class', async () => {
  const mock = await startMock();
  const w = await open(mock);
  const d = w.document;
  assert.equal(d.querySelectorAll('[data-tile]').length, 3);
  assert.equal(d.querySelector('[data-tile="man:u3"]').getAttribute('data-state'), 'offline');
  assert.equal(d.querySelector('[data-tile="man:u1"]').textContent.replace(/\s+/g, ' '), 'PPayload ManagerOnline', 'only icon (letter), name and status');
  assert.ok(d.documentElement.className.includes('ps5-console'));
  assert.equal(d.activeElement.getAttribute('data-tile'), 'man:u1', 'the first tile is focused after load');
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

const btnIn = (d, txt) => { const ms = d.querySelectorAll('.modal'); return Array.from(ms[ms.length - 1].querySelectorAll('.btn')).find((b) => b.textContent === txt); };
const items = (d) => Array.from(d.querySelectorAll('.modal .menu-item')).map((b) => b.textContent);
async function menu(d, id, action) {
  d.querySelector(`[data-act="more"][data-for="${id}"]`).click();
  await until(() => d.querySelector('.modal .menu'));
  if (action) btnIn(d, action).click();
}

test('add, edit and delete a tile: name, port and page; the rest is folded; only changes are sent', async () => {
  const mock = await startMock({ scenario: 'pm' });
  const w = await open(mock, 'Mozilla/5.0 (iPhone) AppleWebKit/605.1.15');
  const d = w.document;
  d.getElementById('btn-add').click();
  await until(() => d.getElementById('tile-name'));
  assert.equal(d.querySelector('.modal input[type=url]'), null, 'no address field');
  assert.ok(d.querySelector('.form-more').hasAttribute('hidden'), 'rare fields are folded');
  assert.equal(d.getElementById('tile-group'), null, 'no group field while there are no groups');
  btnIn(d, 'Save').click();
  assert.equal(d.querySelector('.form-error').textContent, 'Enter a name', 'client-side validation');
  d.getElementById('tile-name').value = 'My NAS';
  btnIn(d, 'Save').click();
  assert.match(d.querySelector('.form-error').textContent, /port/);
  d.getElementById('tile-port').value = '7777';
  d.getElementById('tile-path').value = '/ui';
  d.getElementById('tile-more').click();
  assert.equal(d.querySelector('.form-more').hasAttribute('hidden'), false);
  d.getElementById('tile-pm').click();
  await until(() => d.querySelectorAll('.modal').length === 2 && /FTP server/.test(d.querySelectorAll('.modal')[1].textContent));
  Array.from(d.querySelectorAll('.modal')[1].querySelectorAll('.menu-item')).find((b) => /kstuff/.test(b.textContent)).click();
  await until(() => d.querySelectorAll('.modal').length === 1);
  assert.match(d.getElementById('tile-pm').textContent, /kstuff/);
  btnIn(d, 'Save').click();
  await until(() => d.querySelectorAll('[data-tile]').length === 4, 7000);
  const t = mock.state.tiles[3];
  assert.equal(t.name.en, 'My NAS'); assert.equal(t.url, 'http://{host}:7777/ui');
  await menu(d, t.id, 'Edit');
  await until(() => d.getElementById('tile-name'));
  assert.equal(d.getElementById('tile-port').value, '7777'); assert.equal(d.getElementById('tile-path').value, '/ui');
  d.getElementById('tile-name').value = 'NAS 2';
  btnIn(d, 'Save').click();
  await until(() => mock.state.tiles[3].name.en === 'NAS 2');
  assert.deepEqual(Object.keys(mock.state.log.filter((x) => x.m === 'PATCH').pop().b), ['name'], 'only the name is sent');
  await until(() => !d.querySelector('.modal'));
  await menu(d, t.id, 'Delete');
  await until(() => btnIn(d, 'Cancel'));
  assert.equal(mock.state.tiles.length, 4, 'asks first');
  btnIn(d, 'Delete').click();
  await until(() => mock.state.tiles.length === 3);
  w.close(); mock.close();
});

test('one tile model: same menu for found, unrecognised and own tiles; launch / stop by state; no pin, no ms', async () => {
  const mock = await startMock({ scenario: 'merged' });
  const w = await open(mock); const d = w.document;
  d.getElementById('btn-unknown').click();
  await until(() => d.querySelector('[data-tile="unk:8123"]'));
  const want = {
    'man:u1': ['Open', 'Edit', 'Move', 'Delete'], 'sig:transmission': ['Open', 'Stop', 'Edit', 'Move', 'Hide'],
    'man:u3': ['Open', 'Launch', 'Edit', 'Move', 'Delete'], 'sig:ftpsrv': ['Open', 'Edit', 'Move', 'Hide'], 'unk:8123': ['Open', 'Edit', 'Hide'],
  };
  for (const id of Object.keys(want)) {
    await menu(d, id);
    assert.deepEqual(items(d), want[id], id);
    key(w, 'Escape', 27);
    assert.equal(d.querySelector('.modal'), null);
  }
  assert.doesNotMatch(d.body.textContent, /\bpin|\d ms\b|update/i);
  assert.equal(d.querySelector('[data-act="pin"],[data-act="unpin"],.badge-new,.tile-host'), null);
  w.close(); mock.close();
});

test('hide a found tile (asks), it moves to Settings -> Hidden tiles and comes back', async () => {
  const mock = await startMock({ scenario: 'discovery' });
  const w = await open(mock); const d = w.document;
  await menu(d, 'sig:ftpsrv', 'Hide');
  await until(() => btnIn(d, 'Cancel'));
  await until(() => d.activeElement === btnIn(d, 'Hide'));             // Cross = do it, Circle = back
  assert.equal(mock.state.log.length, 0);
  btnIn(d, 'Hide').click();
  await until(() => !d.querySelector('[data-tile="sig:ftpsrv"]'), 7000);
  assert.deepEqual(mock.state.log.pop().b, { hidden: true });
  d.getElementById('btn-settings').click();
  await until(() => d.querySelector('[data-act="unhide"][data-for="sig:ftpsrv"]'));
  d.querySelector('[data-act="unhide"][data-for="sig:ftpsrv"]').click();
  await until(() => /Nothing is hidden/.test(d.getElementById('card-hidden').textContent), 7000);
  assert.ok(d.activeElement.hasAttribute('data-nav'), 'focus is not lost');
  d.getElementById('btn-back').click();
  await until(() => d.querySelector('[data-tile="sig:ftpsrv"]'));
  w.close(); mock.close();
});

test('regression: saving a found or unrecognised service without touching the name does not change the name', async () => {
  const mock = await startMock({ scenario: 'discovery' });
  const w = await open(mock); const d = w.document;
  d.getElementById('btn-unknown').click();
  for (const id of ['unk:8123', 'sig:ftpsrv']) {
    await menu(d, id, 'Edit');
    await until(() => d.getElementById('tile-name'));
    btnIn(d, 'Save').click();                                          // nothing changed: nothing is sent
    await until(() => !d.querySelector('.modal'));
    assert.equal(mock.state.log.length, 0, id);
  }
  await menu(d, 'unk:8123', 'Edit');
  await until(() => d.getElementById('tile-name'));
  d.getElementById('tile-path').value = '/admin';
  btnIn(d, 'Save').click();
  await until(() => mock.state.log.some((x) => x.m === 'PATCH'));
  const p = mock.state.log.find((x) => x.m === 'PATCH');
  assert.equal(p.id, 'unk:8123'); assert.deepEqual(Object.keys(p.b).sort(), ['check', 'url']);
  assert.equal(mock.state.tiles.find((x) => x.id === 'unk:8123').name, null);
  await until(() => /Service :8123/.test(d.querySelector('[data-tile="unk:8123"]').textContent));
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
  await until(() => d.querySelector('.settings h2') && d.querySelector('.settings h2').textContent === RUJ['settings.appearance'], 7000);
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

test('home: unrecognised group is folded, gone services are not shown; search and full search; settings cards', async () => {
  const mock = await startMock({ scenario: 'discovery' });
  try {
    const w = await open(mock);
    const d = w.document;
    assert.equal(d.querySelector('[data-tile="unk:8123"]'), null, 'folded');
    assert.match(d.getElementById('btn-unknown').textContent, /Unrecognised \(1\)/);
    d.getElementById('btn-unknown').focus();
    d.getElementById('btn-unknown').click();
    assert.match(d.querySelector('[data-tile="unk:8123"]').textContent, /Service :8123/);
    assert.equal(d.activeElement.id, 'btn-unknown', 'focus stays on the toggle');
    assert.equal(d.querySelector('[data-tile="sig:old"]'), null, 'not seen for a day and not launchable');
    d.getElementById('btn-scan').click();
    await until(() => mock.state.scans === 1);
    assert.equal(mock.state.lastScanMode, 'quick');
    await until(() => /Searching/.test(d.getElementById('btn-scan').textContent));
    d.getElementById('btn-settings').click();
    await until(() => d.querySelector('.settings'));
    assert.deepEqual(Array.from(d.querySelectorAll('.settings .card > h2')).map((x) => x.textContent), ['Appearance', 'Tiles', 'Data and service', 'About']);
    assert.match(d.getElementById('shortcut-state').textContent, /installed/);
    const sc = d.getElementById('btn-shortcut'), other = d.getElementById('set-reset');
    assert.equal(sc.className, other.className, 'same look as the other buttons of the card');
    assert.equal(sc.parentNode.className, other.parentNode.className);
    sc.click();
    await until(() => mock.state.shortcutAction === 'reinstall');
    d.getElementById('btn-scan-full').click();
    await until(() => d.querySelector('.modal'));
    btnIn(d, 'Full search').click();
    await until(() => mock.state.scans === 2 && mock.state.lastScanMode === 'full');
    const f = d.querySelector('footer.foot');
    assert.equal(f.firstChild.textContent, 'Created with  by xyzroe \u00a9 2026 GPL-3.0');
    assert.equal(f.querySelectorAll('a').length, 1); assert.equal(f.querySelector('a').textContent, 'GitHub');
    w.close();
  } finally { mock.close(); }
});
