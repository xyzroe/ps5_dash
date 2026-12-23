// SPDX-License-Identifier: GPL-3.0-or-later
import fs from 'node:fs';
const RUJ = JSON.parse(fs.readFileSync(new URL('../locales/ru.json', import.meta.url), 'utf8')); // Russian UI text is not repeated in tests: expected strings come from the locale
// ui-fixes-2 UI test (bundle in jsdom against the mock server): no photo tab, pattern scale slider (Left/Right on the
// focused track, debounced save), header text colour (auto contrast, swatches, hex), console picture picker
// (disks -> folder -> preview -> import; too-large files refused; Escape closes). Cross = native click only.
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
const keyOn = (w, el, k, code) => el.dispatchEvent(new w.KeyboardEvent('keydown', { key: k, keyCode: code || 0, bubbles: true, cancelable: true }));
const headFg = (d) => d.documentElement.style.getPropertyValue('--head-fg');

test('pattern scale: arrows on the focused slider change it live, one debounced PUT, focus stays', async () => {
  const mock = await startMock();
  mock.state.settings.background = { kind: 'pattern', value: 'hex', fit: 'tile', dim: 0.4, scale: 100 };
  const w = await open(mock); const d = w.document;
  w.location.hash = '#/settings';
  await until(() => d.querySelector('#sl-scale .slider-track'));
  const tr = d.querySelector('#sl-scale .slider-track');
  tr.focus();
  keyOn(w, tr, 'ArrowRight', 39); keyOn(w, tr, 'ArrowRight', 39);
  assert.equal(d.activeElement, tr, 'Left/Right do not move the focus away');
  assert.equal(tr.getAttribute('aria-valuenow'), '120');
  assert.match(d.querySelector('#bg .bg-img').getAttribute('style'), /background-size:67px 67px/, 'applied live (56 px * 1.2)');
  await until(() => mock.state.log.some((x) => x.m === 'PUT settings' && x.b.background && x.b.background.scale === 120));
  assert.equal(mock.state.log.filter((x) => x.m === 'PUT settings').length, 1, 'debounced');
  keyOn(w, d.querySelector('#sl-scale .slider-track'), 'ArrowLeft', 37);
  d.querySelectorAll('#sl-scale .step')[0].click();                                  // Cross on − (native click)
  await until(() => mock.state.settings.background.scale === 100);
  for (let i = 0; i < 40; i++) keyOn(w, d.querySelector('#sl-scale .slider-track'), 'ArrowLeft', 37);
  await until(() => mock.state.settings.background.scale === 50);
  mock.close();
});

test('header colour: auto follows the background contrast; swatch and hex are saved and applied', async () => {
  const mock = await startMock();
  mock.state.settings.background = { kind: 'color', value: '#e9edf3', fit: 'cover', dim: 0.4, scale: 100 };
  const w = await open(mock); const d = w.document;
  assert.equal(headFg(d), '#111418', 'dark text on a light background colour');
  w.location.hash = '#/settings';
  await until(() => d.getElementById('card-head'));
  assert.equal(d.getElementById('head-contrast'), null, 'readable: no message');
  const sw = d.querySelector('#card-head .swatch[aria-label="#ffffff"]');
  sw.click();
  assert.equal(headFg(d), '#ffffff', 'applied at once');
  await until(() => mock.state.settings.header_color === '#ffffff');
  await until(() => d.getElementById('head-contrast'));   // white on light = low contrast warning
  const hex = d.getElementById('set-head-hex');
  hex.value = '#123456'; hex.dispatchEvent(new w.Event('change'));
  await until(() => mock.state.settings.header_color === '#123456');
  hex.value = 'blue'; hex.dispatchEvent(new w.Event('change'));
  await until(() => /#rrggbb/.test((d.getElementById('toast') || {}).textContent || ''));
  d.getElementById('head-auto').click();
  await until(() => mock.state.settings.header_color === 'auto');
  // dark background colour -> white text
  mock.state.settings.background = { kind: 'color', value: '#101826', fit: 'cover', dim: 0.4, scale: 100 };
  d.querySelector('.bg-thumb[data-bg-value="#101826"]') ? d.querySelector('.bg-thumb[data-bg-value="#101826"]').click() : null;
  await until(() => headFg(d) === '#ffffff');
  mock.close();
});

test('console picker: disks -> folder -> preview -> import sets the background; too large refused; Escape closes', async () => {
  const mock = await startMock();
  const w = await open(mock); const d = w.document;
  w.location.hash = '#/settings';
  await until(() => d.getElementById('card-bg'));
  btnText(d, 'My pictures', d.getElementById('card-bg')).click();
  await until(() => d.getElementById('bg-pick-console'));
  d.getElementById('bg-pick-console').click();
  await until(() => d.querySelector('.modal .picker-row[data-path="/mnt/usb0"]'));
  assert.ok(d.querySelector('.modal .picker-row[data-path="/data"]'));
  d.querySelector('.modal .picker-row[data-path="/mnt/usb0"]').click();
  await until(() => d.querySelector('.modal .picker-row[data-path="/mnt/usb0/Pics"]'));
  assert.equal(d.querySelector('.modal .picker-row[data-kind="up"]').getAttribute('data-path'), '', 'up from a root = disk list');
  d.querySelector('.modal .picker-row[data-path="/mnt/usb0/Pics"]').click();
  await until(() => d.querySelector('.modal .picker-row[data-kind="file"]'));
  const huge = d.querySelector('.picker-row[data-path="/mnt/usb0/Pics/huge.png"]');
  assert.equal(huge.getAttribute('aria-disabled'), 'true');
  huge.click();
  await until(() => /too large/.test((d.getElementById('toast') || {}).textContent || ''));
  assert.ok(!mock.state.log.some((x) => x.m === 'POST import'), 'no import of a too-large file');
  const sun = d.querySelector('.picker-row[data-path="/mnt/usb0/Pics/sunset.jpg"]');
  sun.focus(); sun.dispatchEvent(new w.Event('focus'));
  await until(() => /fs\/file\?path=%2Fmnt%2Fusb0%2FPics%2Fsunset\.jpg/.test(d.querySelector('.picker-img').getAttribute('src') || ''));
  sun.click();
  await until(() => mock.state.settings.background.kind === 'upload' && mock.state.settings.background.value === 'b1.jpg');
  assert.equal(d.querySelector('.modal'), null, 'dialog closed after the import');
  // Escape (Circle) closes the dialog
  d.getElementById('bg-pick-console').click();
  await until(() => d.querySelector('.modal .picker-row'));
  key(w, 'Escape', 27);
  await until(() => !d.querySelector('.modal'));
  mock.close();
});

test('russian labels for the new controls', async () => {
  const mock = await startMock();
  mock.state.settings.lang = 'ru';
  mock.state.settings.background = { kind: 'pattern', value: 'dots', fit: 'tile', dim: 0.4, scale: 100 };
  const w = await open(mock); const d = w.document;
  w.location.hash = '#/settings';
  await until(() => d.getElementById('card-head'));
  assert.match(d.getElementById('card-head').textContent, new RegExp(RUJ['head.title']));
  assert.match(d.getElementById('card-bg').textContent, new RegExp(RUJ['bg.scale']));
  mock.close();
});

test('settings export / import through the console disks; reset with confirmation; console shows only the disk picker', async () => {
  for (const [ua, native] of [[undefined, false], ['Mozilla/5.0 (Windows NT 10.0) AppleWebKit/537.36 Chrome/120', true]]) {
    const mock = await startMock();
    const w = await open(mock, ua); const d = w.document;
    w.location.hash = '#/settings';
    await until(() => d.getElementById('set-export-fs'));
    assert.equal(!!d.getElementById('set-export'), native, 'browser download only off the console');
    assert.equal(!!d.querySelector('#set-import-fs + * input[type=file], .set-row input[type=file][accept*=json]'), native, 'native import only off the console');
    if (!native) {
      // export: folder + name
      d.getElementById('set-export-fs').click();
      await until(() => d.querySelector('.modal .picker-row[data-path="/mnt/usb0"]'));
      assert.ok(d.getElementById('picker-save').hasAttribute('disabled'), 'no saving into the disk list');
      d.querySelector('.modal .picker-row[data-path="/mnt/usb0"]').click();
      await until(() => d.querySelector('.modal .picker-row[data-path="/mnt/usb0/dash.json"]'));
      d.querySelector('.modal .picker-row[data-path="/mnt/usb0/dash.json"]').click();
      assert.equal(d.getElementById('picker-name').value, 'dash.json', 'existing file fills the name');
      d.getElementById('picker-name').value = '../x.json';
      d.getElementById('picker-save').click();
      await until(() => /Name:/.test((d.getElementById('toast') || {}).textContent || ''));
      d.getElementById('picker-name').value = 'my-dash.json';
      d.getElementById('picker-save').click();
      await until(() => mock.state.log.some((x) => x.m === 'POST export/fs' && x.b.dir === '/mnt/usb0' && x.b.name === 'my-dash.json'));
      await until(() => !d.querySelector('.modal'));
      // import: a .json from a disk
      d.getElementById('set-import-fs').click();
      await until(() => d.querySelector('.modal .picker-row[data-path="/mnt/usb0"]'));
      d.querySelector('.modal .picker-row[data-path="/mnt/usb0"]').click();
      await until(() => d.querySelector('.modal .picker-row[data-path="/mnt/usb0/dash.json"]'));
      d.querySelector('.modal .picker-row[data-path="/mnt/usb0/dash.json"]').click();
      await until(() => mock.state.log.some((x) => x.m === 'POST import/fs' && x.b.path === '/mnt/usb0/dash.json'));
      await until(() => !d.querySelector('.modal'));
      // reset: asks first
      mock.state.settings.theme = 'light';
      d.getElementById('set-reset').click();
      await until(() => d.querySelector('.modal'));
      assert.equal(mock.state.log.some((x) => x.m === 'POST settings/reset'), false);
      btnText(d, 'Reset settings', d.querySelector('.modal')).click();
      await until(() => mock.state.log.some((x) => x.m === 'POST settings/reset'));
      assert.equal(mock.state.settings.theme, 'dark');
      // footer: author, licence, repository link
      const f = d.querySelector('footer.foot');
      assert.match(f.textContent, /by xyzroe/);
      assert.equal(f.querySelector('a.foot-link').getAttribute('href'), 'https://github.com/xyzroe/ps5_dash');
    }
    mock.close();
  }
});
