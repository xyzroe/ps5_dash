// SPDX-License-Identifier: GPL-3.0-or-later
// fix3: Circle leaves the browser when nothing is open (no history entries, no preventDefault), Cross in pad mode
// activates our focused element (not the one under the hidden cursor), console shows only the server file picker.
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
const PC = 'Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 Chrome/131 Safari/537.36';
const press = (w, k, code) => { const e = new w.KeyboardEvent('keydown', { key: k, keyCode: code || 0, bubbles: true, cancelable: true }); w.document.activeElement.dispatchEvent(e); return e; };
/* what the PS5 browser sends for Cross: a native click (detail 1) at the cursor, preceded by mousedown */
const nativeClick = (w, el) => {
  const md = new w.MouseEvent('mousedown', { bubbles: true, cancelable: true, detail: 1 }); el.dispatchEvent(md);
  const c = new w.MouseEvent('click', { bubbles: true, cancelable: true, detail: 1 }); el.dispatchEvent(c);
  return { md, c };
};
const moveMouse = (w, x, y) => w.document.dispatchEvent(new w.MouseEvent('mousemove', { bubbles: true, clientX: x, clientY: y, screenX: x, screenY: y }));

test('Escape: untouched when nothing is open (browser goes back / exits); consumed when it closes something', async () => {
  const mock = await startMock();
  const w = await open(mock); const d = w.document;
  const h0 = w.history.length;
  d.querySelector('[data-tile="man:u1"]').focus();
  assert.equal(press(w, 'Escape', 27).defaultPrevented, false, 'home, nothing open: browser keeps Circle');
  // tile menu (dialog) -> closes, prevented
  press(w, 'F2', 113);
  await until(() => d.querySelector('.modal'));
  assert.equal(press(w, 'Escape', 27).defaultPrevented, true);
  assert.equal(d.querySelector('.modal'), null);
  // settings page: F3 opens without a history entry, Escape closes it, then Escape is free again
  assert.equal(press(w, 'F3', 114).defaultPrevented, true);
  await until(() => d.querySelector('.settings'));
  assert.equal(w.history.length, h0, 'settings leave no history entry');
  assert.equal(press(w, 'Escape', 27).defaultPrevented, true);
  await until(() => !d.querySelector('.settings'));
  assert.equal(press(w, 'Escape', 27).defaultPrevented, false);
  // settings button and back button: same, no entries
  d.getElementById('btn-settings').click();
  await until(() => d.getElementById('btn-back'));
  d.getElementById('btn-back').click();
  await until(() => d.getElementById('btn-settings'));
  assert.equal(w.history.length, h0);
  // edit mode is closable too
  d.getElementById('btn-edit').click();
  assert.equal(press(w, 'Escape', 27).defaultPrevented, true);
  assert.equal(press(w, 'Escape', 27).defaultPrevented, false);
  mock.close();
});

test('F3: toggles settings; with a dialog open it is left to the browser (not prevented)', async () => {
  const mock = await startMock();
  const w = await open(mock); const d = w.document;
  d.querySelector('[data-tile="man:u1"]').focus();
  press(w, 'F3', 114); await until(() => d.querySelector('.settings'));
  assert.equal(press(w, 'F3', 114).defaultPrevented, true);
  await until(() => !d.querySelector('.settings'));
  d.querySelector('[data-tile="man:u1"]').focus();
  press(w, 'F2', 113); await until(() => d.querySelector('.modal'));
  assert.equal(press(w, 'F3', 114).defaultPrevented, false, 'dialog open: browser menu not blocked');
  mock.close();
});

test('Cross in pad mode activates the focused tile, not the element under the cursor; pointer mode untouched; no double fire', async () => {
  const mock = await startMock();
  const w = await open(mock, PC); const d = w.document;
  const opened = []; w.open = (u) => { opened.push(u); return null; };
  const t1 = d.querySelector('[data-tile="man:u1"]');
  t1.focus();
  press(w, 'ArrowRight', 39);
  const focused = d.activeElement;
  assert.notEqual(focused, t1);
  // the hidden cursor sits on the edit button: Cross must open the focused tile and not toggle edit mode
  const r = nativeClick(w, d.getElementById('btn-edit'));
  assert.equal(r.md.defaultPrevented, true, 'focus not stolen');
  assert.equal(r.c.defaultPrevented, true);
  assert.equal(d.getElementById('btn-edit').getAttribute('aria-pressed'), 'false');
  assert.equal(opened.length, 1, 'focused tile opened once');
  const n1 = opened.length;
  // click right on the focused element: passes as is, exactly once
  nativeClick(w, focused);
  assert.ok(opened.length - n1 <= 1, 'no double fire');
  // a real pointer movement switches to pointer mode: clicks go where the pointer is
  moveMouse(w, 10, 10); moveMouse(w, 60, 40);
  d.getElementById('btn-edit').dispatchEvent(new w.MouseEvent('click', { bubbles: true, cancelable: true, detail: 1 }));
  assert.equal(d.getElementById('btn-edit').getAttribute('aria-pressed'), 'true', 'pointer click works normally');
  mock.close();
});

test('pad mode: synthetic mousemove with the same coordinates (after scroll) keeps pad mode; dialogs and sliders take Cross', async () => {
  const mock = await startMock();
  mock.state.settings.background = { kind: 'pattern', value: 'hex', fit: 'tile', dim: 0.4, scale: 100 };
  const w = await open(mock); const d = w.document;
  moveMouse(w, 50, 50);
  d.querySelector('[data-tile="man:u1"]').focus();
  press(w, 'F2', 113);
  await until(() => d.querySelector('.modal'));
  moveMouse(w, 50, 50); moveMouse(w, 51, 50);
  // cursor over the backdrop (would close the dialog): Cross activates the focused menu button instead
  const modal = d.querySelector('.modal');
  await until(() => modal.contains(d.activeElement) && d.activeElement !== modal);
  const focusedBtn = d.activeElement;
  let fired = 0; focusedBtn.addEventListener('click', () => fired++);
  nativeClick(w, modal);
  assert.equal(fired, 1, 'focused dialog button activated exactly once');
  // slider + button in settings
  while (d.querySelector('.modal')) press(w, 'Escape', 27);
  press(w, 'F3', 114);
  await until(() => d.querySelector('.slider'));
  const plus = d.querySelector('.slider .step:last-child');
  plus.focus(); press(w, 'ArrowUp', 38); plus.focus();
  const val0 = d.querySelector('.slider-val').textContent;
  nativeClick(w, d.body);
  assert.notEqual(d.querySelector('.slider-val').textContent, val0, 'Cross on the focused + works with the cursor elsewhere');
  mock.close();
});

test('image file buttons: console = server picker only; PC = server picker and native file input', async () => {
  for (const [ua, native] of [[undefined, false], [PC, true]]) {
    const mock = await startMock();
    mock.state.settings.background = { kind: 'upload', value: '', fit: 'cover', dim: 0.3, scale: 100 };
    const w = await open(mock, ua); const d = w.document;
    d.getElementById('btn-settings').click();
    await until(() => d.getElementById('bg-pick-console'));
    assert.equal(!!d.querySelector('.bg-src input[type=file]'), native, 'background native input on ' + (ua ? 'PC' : 'console'));
    d.getElementById('btn-back').click();
    await until(() => d.getElementById('btn-edit'));
    d.getElementById('btn-edit').click();
    d.querySelector('[data-tile="man:u2"]').click();
    await until(() => d.getElementById('tile-icon'));
    d.getElementById('tile-icon').click();
    await until(() => d.getElementById('icon-pick-console'));
    assert.equal(!!d.querySelector('.icon-src input[type=file]'), native, 'icon native input');
    mock.close();
  }
});
