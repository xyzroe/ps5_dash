// SPDX-License-Identifier: GPL-3.0-or-later
// "PS5 status" page (docs/HW-STATUS-SPEC.md §4): current hardware values by groups, no graphs, no history. Values come
// with SSE `hw` (the stream is opened with ?hw=1 only while this page is on screen, so the console reads its sensors
// only then); without SSE: GET hw every 3 s. Section frames stay, only their bodies are rebuilt: the focus survives.
import { api } from './api';
import { app, errText, toast } from './app';
import { clear, h, icon } from './h';
import { getLang, t } from './i18n';
import { HwDoc, HwGroup, HwGroups } from './types';

// i18n-dynamic: hw.reason. hw.level.

const POLL_MS = 3000, SILENT_MS = 10000;

/* ---- pure helpers (web/test/hwstat.test.mjs) ---- */
/** a delta replaces whole groups; at = when each group arrived (ms), for its age */
export function mergeHw(cur: HwGroups, d: HwDoc, now: number): HwGroups {
  const out: HwGroups = {};
  for (const k in cur) out[k] = cur[k];
  for (const k in d.groups) { const g: any = {}; for (const f in d.groups[k]) g[f] = (d.groups[k] as any)[f]; g.at = now; out[k] = g; }
  return out;
}
/** 0 normal, 1 yellow, 2 red; goes back only 2 below the threshold, so a value at the edge does not blink */
export function nextLevel(prev: number, v: number, warn: number, bad: number): number {
  const up = v >= bad ? 2 : v >= warn ? 1 : 0;
  if (up >= prev) return up;
  return v > (prev === 2 ? bad : warn) - 2 ? prev : prev === 2 && v > warn - 2 ? 1 : up;
}
export function fmtNum(lang: string, v: number, dec: number): string {
  const p = Math.abs(v).toFixed(dec).split('.');
  const ru = lang === 'ru';
  const int = p[0].replace(/\B(?=(\d{3})+$)/g, ru ? ' ' : ',');
  return (v < 0 ? '-' : '') + int + (p[1] ? (ru ? ',' : '.') + p[1] : '');
}
/** decimal units like the PS5 menu: 263.8 GB, 3.99 TB */
export function fmtBytes(lang: string, v: number): string {
  const ru = lang === 'ru';
  if (v >= 1e12) return fmtNum(lang, v / 1e12, 2) + ' ' + (ru ? 'ТБ' : 'TB');
  if (v >= 1e9) return fmtNum(lang, v / 1e9, 1) + ' ' + (ru ? 'ГБ' : 'GB');
  return fmtNum(lang, v / 1e6, 0) + ' ' + (ru ? 'МБ' : 'MB');
}
export function fmtUptime(lang: string, s: number): string {
  const m = Math.floor(s / 60), d = Math.floor(m / 1440), hr = Math.floor(m / 60) % 24, mi = m % 60;
  const u = lang === 'ru' ? [' д', ' ч', ' мин'] : ['d', 'h', 'm'];
  return d ? d + u[0] + ' ' + hr + u[1] : hr ? hr + u[1] + ' ' + mi + u[2] : mi + u[2];
}

/* ---- data ---- */
let groups: HwGroups = {};
let lastAt = 0, polledAt = 0, timer: any = null, watching = false, busy = false;
const levels: { [id: string]: number } = {};
const open: { [id: string]: boolean } = {};

const num = function (v: number, dec?: number) { return fmtNum(getLang(), v, dec || 0); };
const unit = function (k: 'c' | 'w' | 'mhz' | 'ghz' | 'pct'): string {
  const ru = getLang() === 'ru';
  return k === 'c' ? ' °C' : k === 'w' ? ' ' + (ru ? 'Вт' : 'W') : k === 'mhz' ? ' ' + (ru ? 'МГц' : 'MHz') : k === 'ghz' ? ' ' + (ru ? 'ГГц' : 'GHz') : ru ? ' %' : '%';
};
const has = function (g: HwGroup | undefined): boolean { return !!g && (g.status === 'ok' || g.status === 'stale'); };
const ageS = function (g: HwGroup): number { return Math.round(((g.age_ms || 0) + Date.now() - (g.at || 0)) / 1000); };
const val = function (g: string, f: string): number | null { const x = groups[g] as any; return has(x) && typeof x[f] === 'number' ? x[f] : null; };
function level(id: string, v: number | null, warn: number, bad: number): number {
  return levels[id] = v === null ? 0 : nextLevel(levels[id] || 0, v, warn, bad);
}
const LV = ['', 'warn', 'bad'];

/* ---- parts ---- */
function bar(pct: number, lv?: number): HTMLElement {
  return h('span.hw-bar', { 'aria-hidden': 'true' }, h('span', { style: 'width:' + Math.max(0, Math.min(100, pct)).toFixed(1) + '%', 'data-level': LV[lv || 0] || null }));
}
/** one big number of the overview; v = null: "…" (not measured yet) or a dash with the reason */
function big(id: string, label: string, g: string, v: string | null, u: string, lv: number, kind: string, pct?: number | null): HTMLElement {
  const x = groups[g], wait = !x || x.status === 'pending';
  const why = v !== null || wait ? '' : t('hw.reason.' + (x.reason || 'error'));
  const note = why || (x && x.status === 'stale' ? t('hw.ago', { s: ageS(x) }) : lv ? t('hw.level.' + kind + lv) : '');
  return h('div.hw-big', { 'data-id': id, 'data-status': x ? x.status : 'pending', 'data-level': LV[lv] || null, title: why || null },
    h('span.hw-label', { text: label }),
    h('span.hw-num', null, v === null ? (wait ? '…' : '—') : [v, h('span.hw-unit', { text: u })]),
    typeof pct === 'number' && v !== null ? bar(pct, lv) : null,
    h('span.hw-note', { text: note }));
}
function row(label: string, value: string | null, extra?: HTMLElement | null): HTMLElement | null {
  return value === null ? null : h('div.hw-row', null, h('span.hw-label', { text: label }), h('span.hw-val', { text: value }), extra || null);
}
/** a group that has no figures: one line instead of rows; null = it has some */
function absent(g: string): HTMLElement | null {
  const x = groups[g];
  if (has(x)) return x.status === 'stale' ? h('p.hw-old', { text: t('hw.ago', { s: ageS(x) }) }) : null;
  return h('p.hint', { text: x && x.status === 'unavailable' ? t('hw.reason.' + (x.reason || 'error')) : '…' });
}
const cells = function (cls: string, list: (number | null)[], f: (v: number) => (HTMLElement | string)[]): HTMLElement {
  return h('div.hw-cells.' + cls, null, list.map(function (v, i) {
    return h('div.hw-cell', null, h('span.hw-idx', { text: String(i) }), v === null ? h('span.hw-val', { text: '—' }) : f(v));
  }));
};

/* ---- sections: id, title, body; fold = the lower part behind a button ---- */
interface Section { id: string; title: string; body(): (HTMLElement | null)[]; fold?: { label: string; body(): (HTMLElement | null)[] } }
function overview(): (HTMLElement | null)[] {
  const c = val('temps', 'cpu_c'), s = val('temps', 'soc_max_c'), f = val('cooling', 'fan_pct'), w = val('power', 'soc_w');
  const l = val('cpu', 'load_pct'), g = val('clocks', 'gpu_mhz'), gm = groups.game as any;
  const txt = function (v: number | null, d?: number) { return v === null ? null : num(v, d); };
  return [h('div.hw-over', null,
    big('cpu_c', t('hw.cpu'), 'temps', txt(c), unit('c'), level('cpu_c', c, 85, 95), 'temp'),
    big('soc_c', 'SoC', 'temps', txt(s), unit('c'), level('soc_c', s, 85, 95), 'temp'),
    big('fan', t('hw.fan'), 'cooling', txt(f), unit('pct'), level('fan', f, 60, 85), 'fan', f),
    big('power', t('hw.power'), 'power', txt(w, 1), unit('w'), 0, ''),
    big('load', t('hw.load'), 'cpu', txt(l), unit('pct'), 0, '', l),
    big('gpu', 'GPU', 'clocks', g === null ? null : String(g), unit('mhz'), 0, ''),
    big('game', t('hw.game'), 'game', has(gm) ? gm.title_id || t('hw.no_game') : null, '', 0, ''))];
}
function sections(): Section[] {
  const G = groups as any;
  return [
    { id: 'cpu', title: t('hw.sec_cpu'), body: function () {
      const mhz = val('clocks', 'cpu_mhz');
      return [absent('cpu'),
        has(G.cpu) ? h('h3', { text: t('hw.lanes') }) : null,
        has(G.cpu) ? cells('lanes', G.cpu.lanes_pct, function (v) { return [bar(v), h('span.hw-val', { text: num(v) + unit('pct') })]; }) : null,
        mhz !== null ? h('h3', { text: t('hw.cores') }) : null,
        mhz !== null ? cells('cores', G.clocks.cores_mhz, function (v) { return [h('span.hw-val', { text: v >= 1000 ? num(v / 1000, 1) + unit('ghz') : v + unit('mhz') })]; }) : null];
    } },
    { id: 'temps', title: t('hw.sec_temps'), body: function () {
      const p = val('power', 'soc_peak_w');
      return [absent('power'), row(t('hw.power_peak'), p === null ? null : num(p, 1) + unit('w'))];
    }, fold: { label: t('hw.sensors'), body: function () {
      return [absent('temps'), has(G.temps) ? cells('sensors', G.temps.soc_c, function (v) { return [h('span.hw-val', { text: num(v) + unit('c') })]; }) : null,
        h('p.hint', { text: t('hw.sensors_hint') })];
    } } },
    { id: 'memory', title: t('hw.sec_memory'), body: function () {
      const g = val('memory', 'game_bytes'), u = val('memory', 'swap_used'), tot = val('memory', 'swap_total'), L = getLang();
      return [absent('memory'), has(G.memory) ? row(t('hw.game_mem'), g === null ? t('hw.no_game') : fmtBytes(L, g)) : null,
        u !== null && tot ? row(t('hw.swap'), u > 0 ? t('hw.of', { a: fmtBytes(L, u), b: fmtBytes(L, tot) }) : t('hw.swap_unused'), u > 0 ? bar(100 * u / tot) : null) : null];
    } },
    { id: 'storage', title: t('hw.sec_storage'), body: function () {
      return [absent('storage'), has(G.storage) ? G.storage.disks.map(function (d: any) {
        const used = d.total ? 100 * (1 - d.free / d.total) : 0, lv = level('disk-' + d.id, used, 85, 95), n = parseInt(d.id.replace(/\D/g, ''), 10) + 1;
        return h('div.hw-disk', { 'data-id': d.id, 'data-level': LV[lv] || null },
          row(d.kind === 'internal' ? t('hw.disk_internal') : d.kind === 'ext' ? t('hw.disk_ext', { num: n }) : t('hw.disk_usb', { num: n }),
            t('hw.free_of', { a: fmtBytes(getLang(), d.free), b: fmtBytes(getLang(), d.total) }), bar(used, lv)),
          lv ? h('span.hw-note', { text: t('hw.level.disk' + lv) }) : null);
      }) : null];
    } },
    { id: 'game', title: t('hw.sec_procs'), body: function () { return []; }, fold: { label: t('hw.procs_show'), body: function () {
      const c = val('game', 'cpu_pct'), n = val('game', 'processes');
      return [absent('game'), row(t('hw.game_cpu'), c === null ? null : num(c, 1) + unit('pct')),
        has(G.game) ? G.game.top.map(function (x: any) { return row(x.name, x.cpu_pct === null ? null : num(x.cpu_pct, 1) + unit('pct')); }) : null,
        row(t('hw.procs_total'), n === null ? null : num(n))];
    } } },
    { id: 'system', title: t('hw.sec_system'), body: function () {
      const s = G.system, up = val('system', 'uptime_s'), b = val('system', 'boots'), on = val('system', 'on_s');
      return [has(s) ? null : absent('system'), row(t('hw.model'), has(s) ? s.model : null), row(t('hw.fw'), has(s) ? s.fw : null),
        row(t('hw.uptime'), up === null ? null : fmtUptime(getLang(), up + (Date.now() - s.at) / 1000)),
        row(t('hw.boots'), b === null ? null : num(b)), row(t('hw.on_time'), on === null ? null : num(on / 3600) + ' ' + t('hw.hours'))];
    } },
  ];
}

/* ---- page ---- */
function put(el: HTMLElement | null, parts: (HTMLElement | null)[]): void { if (el) { clear(el); el.appendChild(h('div', null, parts)); } }
function fresh(): string { return !lastAt ? t('hw.waiting') : t('hw.updated', { s: Math.max(0, Math.round((Date.now() - lastAt) / 1000)) }); }
function fill(): void {
  put(document.getElementById('hw-over'), overview());
  sections().forEach(function (s) {
    put(document.getElementById('hw-body-' + s.id), s.body());
    if (s.fold) put(document.getElementById('hw-fold-' + s.id), open[s.id] ? s.fold.body() : []);
  });
  let off = false;
  for (const k in groups) if (groups[k].reason === 'hung' || groups[k].reason === 'skipped') off = true;
  const r = document.getElementById('hw-retry');
  if (r) r.style.display = off ? '' : 'none';
  tick();
}
function tick(): void { const f = document.getElementById('hw-fresh'); if (f) f.textContent = fresh(); }

export function statusPage(): HTMLElement {
  const secs = sections();
  return h('div.hw', null,
    h('section.card.hw-wide', { id: 'hw-card-over', tabindex: '0', 'data-nav': '', 'aria-label': t('hw.title') },
      h('div.hw-head', null, h('h2', { text: t('hw.title') }), h('span#hw-fresh.muted')), h('div#hw-over')),
    h('div.hw-cards', null, [secs.slice(0, 2), secs.slice(2)].map(function (col) { return h('div.hw-col', null, col.map(function (s) {
      const fold = s.fold;
      return h('section.card', { id: 'hw-card-' + s.id, tabindex: fold ? null : '0', 'data-nav': fold ? null : '', 'aria-label': s.title },
        h('h2', { text: s.title }), h('div', { id: 'hw-body-' + s.id }),
        fold ? h('button.btn.small.hw-toggle', { type: 'button', 'data-nav': '', id: 'hw-toggle-' + s.id, 'aria-expanded': String(!!open[s.id]), onClick: function (e: Event) {
          open[s.id] = !open[s.id]; (e.currentTarget as HTMLElement).setAttribute('aria-expanded', String(open[s.id])); fill();
        } }, h('span', { text: fold.label })) : null,
        fold ? h('div', { id: 'hw-fold-' + s.id }) : null);
    })); })),
    h('div#hw-retry', { style: 'display:none' }, h('p.hint', { text: t('hw.off_note') }),
      h('button.btn', { type: 'button', 'data-nav': '', id: 'hw-retry-btn', onClick: function () {
        api.hwReset().then(poll, function (e) { toast(errText(e), 'error'); });
      } }, icon('refresh'), h('span', { text: t('hw.retry') }))));
}

/** SSE `hw` or the answer of GET hw */
export function onHw(d: HwDoc): void {
  if (!watching || !d || !d.groups) return;
  lastAt = Date.now();
  groups = mergeHw(groups, d, lastAt);
  fill();
}
function poll(): void {
  if (busy) return;
  busy = true; polledAt = Date.now();
  api.hw().then(function (r) { busy = false; onHw(r.data); }, function () { busy = false; });
}
/** after every render and visibility change: watch the sensors only while the page is really on screen */
export function syncStatus(): void {
  const on = app.route === 'status' && !document.hidden;
  if (on !== watching) {
    watching = on;
    groups = {}; lastAt = 0;                    // old figures must not look current on the next visit
    app.watchHw(on);
    if (timer) { clearInterval(timer); timer = null; }
    if (on) {
      if (app.mode !== 'live') poll();
      const began = Date.now();
      timer = setInterval(function () {
        const now = Date.now(), silent = now - Math.max(lastAt, began) > SILENT_MS;
        if ((app.mode !== 'live' || silent) && now - polledAt >= POLL_MS) poll();
        tick();
      }, 1000);
    }
  }
  if (on) fill();
}
