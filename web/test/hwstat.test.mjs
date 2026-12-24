// SPDX-License-Identifier: GPL-3.0-or-later
// PS5 status page (bundle in jsdom against the mock server): groups and units (ru/en), thresholds, unavailable / stale /
// pending, SSE ?hw=1 only while the page is visible, polling without SSE, D-pad, Circle, hw_enabled, retry button.
import test from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import { JSDOM } from 'jsdom';
import { ensureDist, loadUnits } from './helpers.mjs';
import { startMock } from './mock-server.mjs';

ensureDist();
const U = await loadUnits();
import fs from 'node:fs';
const RUJ = JSON.parse(fs.readFileSync(new URL('../locales/ru.json', import.meta.url), 'utf8')); // Russian UI text is not repeated in tests: expected strings come from the locale
const esc = (s) => s.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
const ruSrc = (key, subs = {}) => Object.entries(subs).reduce((re, [k, v]) => re.split('\\{' + k + '\\}').join(v), esc(RUJ[key]).replace(/ /g, '[\u00a0 ]'));
const ruRe = (key, subs) => new RegExp(ruSrc(key, subs));
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
async function until(fn, ms = 4000) {
  const t0 = Date.now();
  for (;;) { const v = fn(); if (v) return v; if (Date.now() - t0 > ms) throw new Error('timeout: ' + fn); await wait(20); }
}
/** EventSource over node:http (jsdom has none) */
function esFor(origin, w) {
  return class {
    constructor(u) {
      this.l = {}; w.__es = (w.__es || []).concat(u);
      this.req = http.get(origin + u, { agent: false }, (res) => {
        let buf = '';
        res.setEncoding('utf8');
        res.on('data', (d) => {
          buf += d; let i;
          while ((i = buf.indexOf('\n\n')) >= 0) {
            const b = buf.slice(0, i); buf = buf.slice(i + 2);
            const ev = /^event: (.*)$/m.exec(b), da = /^data: (.*)$/m.exec(b);
            if (ev && !this.dead) (this.l[ev[1]] || []).forEach((f) => f({ data: da ? da[1] : '' }));
          }
        });
        res.on('error', () => {});
      });
      this.req.on('error', () => {});
    }
    addEventListener(n, f) { (this.l[n] = this.l[n] || []).push(f); }
    close() { this.dead = true; this.req.destroy(); }
  };
}
async function open(mock, { sse = true, hash = '' } = {}) {
  const origin = `http://127.0.0.1:${mock.port}`;
  const dom = await JSDOM.fromURL(origin + '/' + hash, {
    runScripts: 'dangerously', resources: 'usable', pretendToBeVisual: true,
    beforeParse(w) {
      if (sse) w.EventSource = esFor(origin, w);
      Object.defineProperty(w.document, 'hidden', { get: () => !!w.__hidden });
      w.HTMLElement.prototype.scrollIntoView = function () {};
      w.HTMLElement.prototype.getBoundingClientRect = function () {      // one column in document order
        const i = Array.from(w.document.querySelectorAll('[data-nav]')).indexOf(this);
        return { left: 100, top: 50 + i * 50, width: 300, height: 40, right: 0, bottom: 0 };
      };
      w.HTMLElement.prototype.getClientRects = function () { return [this.getBoundingClientRect()]; };
    },
  });
  const w = dom.window;
  await until(() => w.document.getElementById('btn-settings') || w.document.querySelector('.hw'));
  return w;
}
const key = (w, k, code) => (w.document.activeElement || w.document).dispatchEvent(new w.KeyboardEvent('keydown', { key: k, keyCode: code, bubbles: true, cancelable: true }));
const txt = (el) => el.textContent.replace(/ /g, ' ');
const big = (d, id) => d.querySelector(`.hw-big[data-id="${id}"]`);
const num = (d, id) => txt(big(d, id).querySelector('.hw-num'));

test('formats and thresholds', () => {
  const s = (x) => x.replace(/ /g, ' ');
  // ru units are not spelled out here: numbers and separators are checked exactly, a unit must be a short letter group
  const noUnits = (x) => x.replace(/[ \u00a0][^\s\d.,]+/g, '');
  assert.equal(noUnits(s(U.fmtBytes('ru', 263.8e9))), '263,8'); assert.equal(s(U.fmtBytes('en', 3.99e12)), '3.99 TB'); assert.equal(s(U.fmtBytes('en', 5e7)), '50 MB');
  assert.equal(noUnits(s(U.fmtUptime('ru', 2 * 86400 + 3 * 3600))), '2 3'); assert.equal(U.fmtUptime('en', 5 * 3600 + 720), '5h 12m'); assert.equal(noUnits(s(U.fmtUptime('ru', 300))), '5');
  assert.equal(s(U.fmtNum('ru', 1000, 0)), '1 000'); assert.equal(U.fmtNum('en', 1234567.89, 1), '1,234,567.9'); assert.equal(U.fmtNum('ru', 29.7, 1), '29,7');
  const seq = [84, 85, 84, 83.5, 83, 95, 94, 93, 80].reduce((a, v) => { a.push(U.nextLevel(a.length ? a[a.length - 1] : 0, v, 85, 95)); return a; }, []);
  assert.deepEqual(seq, [0, 1, 1, 1, 0, 2, 2, 1, 0]);
  const m = U.mergeHw({ a: { status: 'ok', x: 1, at: 1 }, b: { status: 'ok', y: 1, at: 1 } }, { schema: 1, groups: { a: { status: 'pending' } } }, 9);
  assert.deepEqual(m, { a: { status: 'pending', at: 9 }, b: { status: 'ok', y: 1, at: 1 } });
});

test('page: values with units in both languages, live updates, D-pad, folds, Circle; the stream has hw=1 only here', async () => {
  const mock = await startMock(); mock.state.settings.lang = 'ru';
  const w = await open(mock), d = w.document;
  await until(() => mock.streams.size);
  assert.deepEqual(w.__es, ['/api/v1/events']);
  d.getElementById('btn-status').click();
  await until(() => big(d, 'cpu_c') && num(d, 'cpu_c') === '45 °C');
  assert.equal(w.__es[1], '/api/v1/events?hw=1');
  const un = (x) => x.replace(/ \S+$/, '');
  assert.deepEqual(['soc_c', 'fan', 'power', 'load', 'gpu', 'game'].map((i) => un(num(d, i))), ['44', '19', '29,7', '25', '1800', 'PPSA01234']);
  assert.equal(d.querySelectorAll('.lanes .hw-cell').length, 16); assert.equal(d.querySelectorAll('.cores .hw-cell').length, 8);
  assert.equal(un(txt(d.querySelector('.cores .hw-val'))), '3,2');
  assert.match(txt(d.getElementById('hw-body-storage')), new RegExp(ruSrc('hw.disk_internal') + '.*' + ruSrc('hw.free_of', { a: '263,8 \\S+', b: '673,9 \\S+' }) + '.*' + ruSrc('hw.disk_ext', { num: '1' }) + '.*' + ruSrc('hw.free_of', { a: '3,05 \\S+', b: '3,99 \\S+' })));
  assert.match(txt(d.getElementById('hw-body-memory')), new RegExp('6,1 \\S+.*' + ruSrc('hw.swap_unused'))); assert.match(txt(d.getElementById('hw-body-temps')), /51,5 \S+/);
  assert.match(txt(d.getElementById('hw-body-system')), /CFI-1216A.*12\.60.*18 \S+.*500.*1 000 \S+/);
  assert.equal(d.getElementById('hw-retry').style.display, 'none');
  // D-pad reaches every card; Enter opens the folded parts; an update keeps the focus
  d.getElementById('btn-back').focus();
  const seen = [];
  for (let i = 0; i < 9; i++) { key(w, 'ArrowDown', 40); seen.push(d.activeElement.id); }
  for (const id of ['hw-card-over', 'hw-card-cpu', 'hw-toggle-temps', 'hw-card-memory', 'hw-card-storage', 'hw-toggle-game', 'hw-card-system']) assert.ok(seen.includes(id), id + ' in ' + seen);
  assert.equal(d.querySelectorAll('.sensors .hw-cell').length, 0);
  d.getElementById('hw-toggle-temps').focus(); d.activeElement.click();
  assert.equal(d.querySelectorAll('.sensors .hw-cell').length, 16); assert.equal(d.activeElement.id, 'hw-toggle-temps');
  d.getElementById('hw-toggle-game').click(); assert.match(txt(d.getElementById('hw-fold-game')), /22,2 %.*SceShellUI.*98/);
  d.getElementById('hw-toggle-temps').focus();
  mock.sendHw({ temps: { ...mock.state.hw.groups.temps, cpu_c: 87, soc_max_c: 96 }, cooling: { status: 'ok', age_ms: 0, fan_pct: 90 } });
  await until(() => num(d, 'cpu_c') === '87 °C');
  assert.equal(big(d, 'cpu_c').getAttribute('data-level'), 'warn'); assert.match(txt(big(d, 'cpu_c')), ruRe('hw.level.temp1'));
  assert.equal(big(d, 'soc_c').getAttribute('data-level'), 'bad'); assert.equal(big(d, 'fan').getAttribute('data-level'), 'bad');
  assert.equal(un(num(d, 'power')), '29,7', 'groups that were not sent stay');
  assert.equal(d.activeElement.id, 'hw-toggle-temps'); assert.equal(d.querySelectorAll('.sensors .hw-cell').length, 16);
  // hidden tab: back to the ordinary stream; visible again: hw stream
  w.__hidden = true; d.dispatchEvent(new w.Event('visibilitychange'));
  await until(() => mock.streams.size === 1 && ![...mock.streams][0].hw);
  w.__hidden = false; d.dispatchEvent(new w.Event('visibilitychange'));
  await until(() => [...mock.streams].some((s) => s.hw) && num(d, 'cpu_c') === '87 °C');
  key(w, 'Escape', 27);
  await until(() => d.getElementById('btn-status'));
  await until(() => mock.streams.size === 1 && ![...mock.streams][0].hw);
  w.close(); mock.close();
});

test('pending, stale, unavailable, switched-off sensors; English; retry', async () => {
  const mock = await startMock(); mock.state.settings.lang = 'en';
  Object.assign(mock.state.hw.groups, { cpu: { status: 'pending' }, cooling: { status: 'unavailable', reason: 'missing' }, power: { status: 'unavailable', reason: 'skipped' },
    storage: { status: 'unavailable', reason: 'error' }, clocks: { ...mock.state.hw.groups.clocks, status: 'stale', age_ms: 12000 },
    game: { status: 'ok', age_ms: 0, title_id: null, cpu_pct: null, processes: 90, top: [] }, memory: { status: 'ok', age_ms: 0, game_bytes: null, swap_used: 0, swap_total: 0 } });
  mock.state.hw.groups.temps.soc_c[3] = null;
  const w = await open(mock, { hash: '#/status' }), d = w.document;
  await until(() => big(d, 'cpu_c') && num(d, 'cpu_c') === '45 °C');
  assert.equal(num(d, 'load'), '…'); assert.equal(num(d, 'fan'), '—');
  assert.match(txt(big(d, 'fan')), /Not available on this firmware/); assert.equal(big(d, 'fan').title, 'Not available on this firmware');
  assert.equal(num(d, 'gpu'), '1800 MHz'); assert.equal(big(d, 'gpu').getAttribute('data-status'), 'stale'); assert.match(txt(big(d, 'gpu')), /1[23] s ago/);
  assert.equal(num(d, 'game'), 'No game running'); assert.equal(txt(d.getElementById('hw-body-storage')), 'The sensor does not answer');
  assert.doesNotMatch(txt(d.getElementById('hw-body-memory')), /Swap/);
  d.getElementById('hw-toggle-temps').click(); assert.equal(txt(d.querySelectorAll('.sensors .hw-val')[3]), '—');
  assert.equal(d.getElementById('hw-retry').style.display, '');
  d.getElementById('hw-retry-btn').click();
  await until(() => mock.state.log.some((x) => x.m === 'POST hw/reset'));
  w.close(); mock.close();
});

test('no EventSource: GET hw every 3 s while the page is open, none after it', async () => {
  const mock = await startMock();
  const w = await open(mock, { sse: false }), d = w.document;
  const n = () => mock.state.log.filter((x) => x.m === 'GET hw').length;
  await wait(200); assert.equal(n(), 0);
  d.getElementById('btn-status').click();
  await until(() => num(d, 'cpu_c') === '45 °C'); assert.equal(n(), 1);
  await until(() => n() === 2, 6000);
  d.getElementById('btn-back').click(); const k = n(); await wait(4200); assert.equal(n(), k);
  w.close(); mock.close();
});

test('setting off: no menu entry, #/status shows the tiles', async () => {
  const mock = await startMock(); mock.state.settings.hw_enabled = false;
  const w = await open(mock, { hash: '#/status' }), d = w.document;
  await until(() => d.getElementById('btn-settings'));
  assert.equal(d.getElementById('btn-status'), null); assert.equal(d.querySelector('.hw'), null);
  d.getElementById('btn-settings').click();
  (await until(() => Array.from(d.querySelectorAll('[data-name="hw"] [data-value="1"], [data-name="hw"] button')).filter((b) => b.textContent.trim() === 'Yes' || b.textContent.trim() === RUJ['common.yes'])[0])).click();   // the form renders after the click: wait for the button
  await until(() => mock.state.log.some((x) => x.m === 'PUT settings' && x.b.hw_enabled === true));
  assert.ok(!mock.state.log.some((x) => /hw/.test(x.m)));
  w.close(); mock.close();
});
