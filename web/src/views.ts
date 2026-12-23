// SPDX-License-Identifier: GPL-3.0-or-later
// Views: header, notices, tile grid (incremental tile updates by id), settings page (docs/UX-AUDIT.md: what is shown
// and why).
import { api } from './api';
import { app, errText, isConsole, toast } from './app';
import { closeModal as closeModalTop, confirmDialog, segmented, tileEditor, tileMenu } from './dialog';
import { clear, h, icon } from './h';
import { tileIcon } from './icons';
import { moveBar, moving } from './order';
import { mainAction, pmStatusText } from './pm';
import { accentRow, alphaStepper, backgroundCard, fileButton, groupName, groupsCard, headerCard, save } from './custom';
import { has, pickName, t } from './i18n';
import { focusFirst } from './nav';
import { pickConsole } from './picker';
import { hiddenTiles, resolveUrl, tileName, unknownTiles, visibleTiles } from './store';
import { fullScanButton, pageLinkHost, scanButton, scanLabel } from './discovery';
import { statusPage } from './status';
import { Group, Settings, Tile } from './types';

// i18n-dynamic: state. notice. shortcut.state.

export function openTile(tile: Tile): void {
  if (!tile.actions.open) return;
  const url = resolveUrl(tile.url, pageLinkHost());
  if (isConsole) location.href = url;           // the console browser has no tabs worth opening
  else window.open(url, '_blank', 'noopener');
}

export function tileIconOf(tile: Tile, name: string): HTMLElement {
  return tileIcon(tile.icon, name, tile.signatureId, tile.pm_icon, app.state ? app.state.settings.icon_source : 'pm');
}

/** buttons for the service's other web ports (tile.links, e.g. Transmission's web UI on 9092) */
function linkButtons(tile: Tile): HTMLElement[] {
  return (tile.links || []).filter(function (l) { return !!l.url; }).map(function (l) {
    const label = l.name ? pickName(l.name, ':' + l.port) : ':' + l.port;
    const url = resolveUrl(l.url, pageLinkHost());
    return h('a.btn.small.tile-link', { href: url, target: isConsole ? null : '_blank', rel: 'noopener', 'data-nav': '', 'data-act': 'link',
      'data-for': tile.id, title: label + ' (' + url + ')' }, h('span.lbl', { text: label }));
  });
}

/** One look for every tile: icon, name, status; under it the main action (launch / stop) and "More" (all actions). */
export function tileEl(tile: Tile): HTMLElement {
  const name = tileName(tile);
  const menu = function () { tileMenu(tile, function () { openTile(tile); }); };
  const el = h('button.tile', { type: 'button', 'data-nav': '', 'data-tile': tile.id, 'data-state': tile.state, title: name,
    'data-moving': moving.id === tile.id ? '1' : null },
    tileIconOf(tile, name),
    h('span.tile-name', { text: name }),
    h('span.tile-status', null, h('span.dot', { 'aria-hidden': 'true' }), h('span.tile-state', { text: t('state.' + tile.state) })));
  el.addEventListener('click', function () {
    if (moving.id) return;
    if (tile.actions.open) openTile(tile); else menu();
  });
  const wrap = h('div.tile-wrap', { 'data-wrap': tile.id }, el,
    h('div.tile-actions', null, mainAction(tile), linkButtons(tile),
      h('button.btn.small.more', { type: 'button', 'data-nav': '', 'data-act': 'more', 'data-for': tile.id, 'aria-label': t('tile.menu', { name: name }), onClick: menu },
        h('span.lbl', { text: t('tile.more_btn') }), h('span.dots', { 'aria-hidden': 'true', text: '\u2022\u2022\u2022' }))));
  wrap.addEventListener('contextmenu', function (e) {
    e.preventDefault();
    if (!/is-dragging/.test(document.documentElement.className)) menu();
  });
  return wrap;
}

/** SSE patch: replace only the changed tile elements, keep focus */
export function updateTiles(tiles: Tile[]): void {
  tiles.forEach(function (tile) {
    const old = document.querySelector('[data-wrap="' + tile.id.replace(/"/g, '') + '"]') as HTMLElement | null;
    if (!old || !old.parentNode) return;
    const act = document.activeElement as HTMLElement | null;
    const focusSel = act && old.contains(act) ? (act.hasAttribute('data-tile') ? '[data-tile]' : act.getAttribute('data-act') ? '[data-act="' + act.getAttribute('data-act') + '"]' : '') : '';
    const nu = tileEl(tile);
    old.parentNode.replaceChild(nu, old);
    if (focusSel) { const f = (nu.querySelector(focusSel) || nu.querySelector('[data-tile]')) as HTMLElement; f.focus(); }
  });
}

function header(): HTMLElement {
  const b = function (id: string, ic: string, label: string, fn: () => void) {
    return h('button.btn.icon-btn', { type: 'button', 'data-nav': '', id: id, onClick: fn }, icon(ic), h('span.lbl', { text: label }));
  };
  return h('header.top', null,
    h('div.brand', null, h('span.logo', { 'aria-hidden': 'true' }), h('h1', { text: app.route === 'settings' ? t('settings.title') : 'ps5-dash' }),
      h('span#live.live', { 'data-mode': app.mode, role: 'status', text: app.mode === 'offline' && app.state ? t('live.offline') : '' })),
    h('nav.actions', null,
      app.route === 'home' ? [
        scanButton(),
        b('btn-add', 'plus', t('tile.add'), function () { tileEditor(null); }),
        app.state && app.state.settings.hw_enabled !== false ? b('btn-status', 'chip', t('hw.title'), function () { app.go('status'); }) : null,
        b('btn-settings', 'gear', t('settings.title'), function () { app.go('settings'); }),
      ] : b('btn-back', 'back', t('common.back'), function () { app.go('home'); })));
}

function notices(): HTMLElement | null {
  const s = app.state;
  if (!s || !s.notices.length) return null;
  return h('div.notices', { role: 'status' }, s.notices.map(function (n) {
    const k = 'notice.' + n.code;
    return h('div.notice', { 'data-code': n.code, text: has(k) ? t(k, { port: s.server.port, base: s.server.base_port }) : n.detail || n.code });
  }));
}

function home(): HTMLElement {
  const s = app.state!;
  const tiles = visibleTiles(s), unk = unknownTiles(s);
  const groups = (s.groups || []).slice().sort(function (a, b) { return a.order - b.order; });
  const known: { [id: string]: Group } = {};
  groups.forEach(function (g) { known[g.id] = g; });
  const loose = tiles.filter(function (x) { return !x.groupId || !known[x.groupId]; });
  const grid = function (list: Tile[], gid: string | null) {
    return h('div.grid', { 'data-size': s.settings.tile_size, 'data-group-grid': gid, 'aria-label': t('home.tiles') }, list.map(tileEl));
  };
  return h('section.tiles', null,
    tiles.length ? null : h('div.empty', null, h('p', { text: s.tiles.length > unk.length ? t('home.all_hidden') : t('home.empty', { scan: t('scan.button') }) })),
    loose.length ? grid(loose, '') : null,
    groups.map(function (g) {
      const list = tiles.filter(function (x) { return x.groupId === g.id; });
      return list.length ? h('section.group', { 'data-group': g.id }, h('h2.group-title', { text: groupName(g) }), grid(list, g.id)) : null;
    }),
    unk.length ? h('section.group.unknown', null,
      h('button.btn.ghost.group-toggle', { type: 'button', 'data-nav': '', id: 'btn-unknown', 'aria-expanded': String(app.unknownOpen),
        onClick: function () { app.unknownOpen = !app.unknownOpen; app.render(); } }, h('span', { text: t('disc.unknown_group', { count: unk.length }) }), icon('down')),
      app.unknownOpen ? grid(unk, null) : null) : null);
}

/** export of the settings: console disks (folder + name) everywhere, a browser download only off the console */
function exportRow(): HTMLElement {
  const toDisk = h('button.btn', { type: 'button', 'data-nav': '', id: 'set-export-fs', onClick: function () {
    pickConsole({ kind: 'json', save: { name: 'ps5-dash-config.json', onSave: function (dir, name) {
      return api.exportFs(dir, name).then(function (r) { closeModalTop(); toast(t('settings.exported', { path: r.data.path })); });
    } } });
  } }, h('span', { text: t('settings.to_console') }));
  return h('span.row-btns', null, toDisk,
    isConsole ? null : h('a.btn', { href: '/api/v1/export', download: 'ps5-dash-config.json', 'data-nav': '', id: 'set-export' }, h('span', { text: t('settings.download') })));
}

function importRow(): HTMLElement {
  const done = function () { toast(t('settings.imported')); app.refresh(); };
  const fromDisk = h('button.btn', { type: 'button', 'data-nav': '', id: 'set-import-fs', onClick: function () {
    pickConsole({ kind: 'json', onPick: function (path) {
      return api.importFs(path).then(function () { closeModalTop(); done(); });
    } });
  } }, h('span', { text: t('settings.from_console') }));
  const file = isConsole ? null : fileButton(t('settings.from_device'), 'application/json,.json', 512 * 1024, function (f) {
    const r = new FileReader();
    r.onload = function () {
      let cfg: unknown;
      try { cfg = JSON.parse(String(r.result)); } catch (e) { toast(t('err.invalid_json'), 'error'); return; }
      api.importConfig(cfg).then(done, function (e) { toast(errText(e), 'error'); });
    };
    r.readAsText(f);
  });
  return h('span.row-btns', null, fromDisk, file);
}

function resetRow(): HTMLElement {
  return h('span.row-btns', null,
    h('button.btn', { type: 'button', 'data-nav': '', id: 'set-reset', onClick: function () {
      confirmDialog(t('settings.reset_q'), t('settings.reset'), function () {
        api.resetSettings().then(function () { toast(t('settings.reset_done')); app.refresh(); }, function (e) { toast(errText(e), 'error'); });
      }, true);
    } }, h('span', { text: t('settings.reset') })),
    h('button.btn', { type: 'button', 'data-nav': '', id: 'set-delete-tiles', onClick: function () {
      confirmDialog(t('settings.delete_tiles_q'), t('settings.delete_tiles'), function () {
        api.getConfig().then(function (r) {
          const cfg = r.data; cfg.tiles = [];
          return api.putConfig(cfg);
        }).then(function () { toast(t('settings.tiles_deleted')); app.refresh(); }, function (e) { toast(errText(e), 'error'); });
      }, true);
    } }, h('span', { text: t('settings.delete_tiles') })));
}

/** home-screen icon: a button like the others of the card, its state in the hint under the label */
function shortcutButton(): HTMLElement {
  return h('button.btn', { type: 'button', 'data-nav': '', id: 'btn-shortcut', onClick: function () {
    api.shortcut('reinstall').then(function () { toast(t('shortcut.requested')); setTimeout(app.refresh, 1500); },
      function (e) { toast(errText(e), 'error'); });
  } }, h('span', { text: t('shortcut.reinstall') }));
}

function hiddenList(): HTMLElement {
  const list = hiddenTiles(app.state!);
  return h('div#card-hidden', null, h('h3', { text: t('hidden.title') }),
    list.length ? list.map(function (x) {
      return h('div.set-row', null, h('span.set-label', { text: tileName(x) }),
        h('button.btn', { type: 'button', 'data-nav': '', 'data-act': 'unhide', 'data-for': x.id, 'aria-label': t('hidden.show') + ': ' + tileName(x),
          onClick: function () { api.patchTile(x.id, { hidden: false }).then(function () { app.refresh(); }, function (e) { toast(errText(e), 'error'); }); } },
          h('span', { text: t('hidden.show') })));
    }) : h('p.hint', { text: t('hidden.none') }));
}

function settingsPage(): HTMLElement {
  const s = app.state!, st = s.settings, srv = s.server, sc = s.shortcut;
  type C = HTMLElement | null;
  const card = function (id: string, title: string, ...rows: C[]) { return h('section.card', { id: id }, h('h2', { text: title }), rows); };
  const row = function (label: string, ctl: HTMLElement, hint?: string, hintId?: string) {
    return h('div.set-row', null, h('span.set-label', null, label, hint ? h('span.set-hint', { id: hintId || null, text: hint }) : null), ctl);
  };
  const pick = function (name: string, opts: [string, string][], cur: string, cb: (v: string) => void) {
    return segmented(name, opts.map(function (o) { return { value: o[0], label: o[1] }; }), cur, cb);
  };
  const running = s.scan.status === 'running';
  return h('div.settings', null,
    h('div.set-col', null,
      card('card-look', t('settings.appearance'),
        row(t('settings.lang'), pick('lang', [['auto', t('settings.auto')], ['en', 'English'], ['ru', 'Русский']], st.lang, function (v) { save({ lang: v as Settings['lang'] }); })),
        row(t('settings.theme'), pick('theme', [['auto', t('settings.auto')], ['dark', t('settings.dark')], ['light', t('settings.light')]], st.theme, function (v) { save({ theme: v as Settings['theme'] }); })),
        row(t('settings.accent'), accentRow(st)),
        row(t('settings.tile_size'), pick('size', [['s', t('settings.size_s')], ['m', t('settings.size_m')], ['l', t('settings.size_l')]], st.tile_size, function (v) { save({ tile_size: v as Settings['tile_size'] }); })),
        row(t('custom.tile_alpha'), alphaStepper(st)),
        backgroundCard(),
        headerCard())),
    h('div.set-col', null,
      card('card-tiles', t('settings.tiles'),
        row(t('settings.show_offline'), pick('offline', [['1', t('common.yes')], ['0', t('common.no')]], st.show_offline ? '1' : '0', function (v) { save({ show_offline: v === '1' }); })),
        row(t('settings.icon_source'), pick('icon-source', [['pm', 'Payload Manager'], ['builtin', t('settings.icon_builtin')]], st.icon_source || 'pm', function (v) { save({ icon_source: v as Settings['icon_source'] }); })),
        row(t('scan.full_label'), fullScanButton(), running ? scanLabel(s.scan) : t('scan.full_hint'), 'scan-full-state'),
        groupsCard(),
        hiddenList()),
      card('card-data', t('settings.data'),
        row(t('hw.title'), pick('hw', [['1', t('common.yes')], ['0', t('common.no')]], st.hw_enabled !== false ? '1' : '0', function (v) { save({ hw_enabled: v === '1' }); })),
        row(t('settings.export'), exportRow()),
        row(t('settings.import'), importRow()),
        row(t('settings.defaults'), resetRow()),
        sc ? row(t('shortcut.label'), h('span.row-btns', null, shortcutButton()), t('shortcut.state.' + sc.state), 'shortcut-state') : null,
        isConsole ? null : row(t('settings.diag'), h('span.row-btns', null, h('a.btn', { href: '/api/v1/diag', download: 'ps5-dash-diag.json', 'data-nav': '' }, h('span', { text: t('settings.download') }))))),
      card('card-about', t('settings.about'),
        h('dl.about', null,
          h('dt', { text: t('about.version') }), h('dd', { text: srv.version }),
          h('dt', { text: t('about.address') }), h('dd', { text: srv.network === false ? t('about.no_network') : 'http://' + srv.host_ip + ':' + srv.port + '/' }),
          h('dt', { text: 'Payload Manager' }), h('dd#pm-state', { text: pmStatusText() })))));
}

/** footer (home and settings), in the normal flow. The heart is an SVG: the console has no emoji font. */
function footer(): HTMLElement {
  const repo = app.state ? app.state.server.repo : '';
  return h('footer.foot', null,
    h('span', null, 'Created with ', h('span.heart', { role: 'img', 'aria-label': 'love' }, icon('heart')), ' by xyzroe \u00a9 2026 GPL-3.0'),
    repo ? h('a.foot-link', { href: repo, target: '_blank', rel: 'noopener', text: 'GitHub' }) : null);
}

/** selector that finds the focused control again after a re-render, '' if nothing of the page has the focus */
function focusKey(el: Element | null): string {
  if (!el || !el.hasAttribute('data-nav') || !document.getElementById('app')!.contains(el)) return '';
  const q = function (n: string, e?: Element) { const v = (e || el).getAttribute(n); return v === null ? '' : '[' + n + '="' + v.replace(/["\\\\]/g, '') + '"]'; };
  if (el.id) return '#' + el.id;
  if (el.hasAttribute('data-tile')) return q('data-tile');
  if (el.hasAttribute('data-act')) return q('data-act') + q('data-for');
  if (el.hasAttribute('data-bg-value')) return q('data-bg-kind') + q('data-bg-value');
  const seg = (el as HTMLElement).closest('.seg');
  if (seg && el.hasAttribute('data-value')) return q('data-name', seg) + ' ' + q('data-value');
  const box = (el as HTMLElement).closest('[id]');
  if (box && el.getAttribute('role') === 'slider') return '#' + box.id + ' [role="slider"]';
  if (box && box.id !== 'app') return '#' + box.id + ' ' + (el.hasAttribute('aria-label') ? q('aria-label') : '[data-nav]');
  return '[data-nav]';
}

export function renderApp(root: HTMLElement): void {
  const back = focusKey(document.activeElement);
  clear(root);
  root.appendChild(header());
  const n = notices();
  if (n) root.appendChild(n);
  if (!app.state) { root.appendChild(h('p.loading', { text: t('home.loading') })); return; }
  root.appendChild(h('main', null, app.route === 'settings' ? settingsPage() : app.route === 'status' ? statusPage() : home()));
  root.appendChild(footer());
  const bar = moveBar();
  if (bar) root.appendChild(bar);
  if (back) {
    const el = document.querySelector(back) as HTMLElement | null;
    if (el) el.focus();
    else if (!document.querySelector('.modal')) focusFirst();      // the focused thing is gone: never lose the focus
  }
}

export function setLiveMode(m: string): void {
  const el = document.getElementById('live');
  if (!el) return;
  el.setAttribute('data-mode', m);
  el.textContent = m === 'offline' ? t('live.offline') : '';      // only trouble is worth a word
}
