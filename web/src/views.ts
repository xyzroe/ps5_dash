// SPDX-License-Identifier: GPL-3.0-or-later
// Views: header, notices, tile grid (incremental tile updates by id), settings page.
import { api } from './api';
import { app, errText, isConsole, toast } from './app';
import { segmented, tileEditor, tileMenu } from './dialog';
import { clear, h, icon } from './h';
import { tileIcon } from './icons';
import { moving } from './order';
import { pmCard, tileActions } from './pm';
import { accentRow, backgroundCard, groupName, groupsCard, headerCard, save } from './custom';
import { getLang, has, pickName, t } from './i18n';
import { focusEl } from './nav';
import { countByState, inactiveTiles, resolveUrl, visibleTiles } from './store';
import { discoverySettings, isFound, newBadge, pageLinkHost, pinTile, scanButton, tileName } from './discovery';
import { Group, Settings, Tile } from './types';

// i18n-dynamic: state. live. notice.

export function openTile(tile: Tile): void {
  if (!tile.actions.open) return;
  const url = resolveUrl(tile.url, pageLinkHost());
  if (isConsole) location.href = url;           // the console browser has no tabs worth opening
  else window.open(url, '_blank', 'noopener');
}


function stateLabel(tile: Tile): string {
  if (tile.state === 'online') return tile.rttMs !== null ? t('state.online_rtt', { ms: tile.rttMs }) : t('state.online');
  return t('state.' + tile.state);
}

function hostPort(tile: Tile): string {
  const u = resolveUrl(tile.url, pageLinkHost()).replace(/^https?:\/\//, '');
  const end = u.search(/[/?#]/);
  return end < 0 ? u : u.slice(0, end);
}

function versionBadge(tile: Tile): HTMLElement | null {
  const pm = tile.pm;
  if (!pm || !pm.installed) return null;
  if (pm.update_available && pm.latest_version) return h('span.badge.upd', { text: t('pm.badge_update', { v: pm.latest_version }) });
  return pm.installed_version ? h('span.badge', { text: pm.installed_version }) : null;
}
/** tile = wrapper (data-wrap) with the tile button and, if allowed, the Payload Manager buttons under it */
export function tileEl(tile: Tile): HTMLElement {
  const name = tileName(tile);
  const el = h('button.tile', { type: 'button', 'data-nav': '', 'data-tile': tile.id, 'data-state': tile.state, title: name,
    'data-found': isFound(tile) ? (tile.discovery!.unknown ? 'unknown' : 'sig') : null,
    'data-moving': moving.id === tile.id ? '1' : null },
    tileIcon(tile.icon, name, tile.signatureId),
    h('span.tile-body', null,
      h('span.tile-name', { text: name }),
      h('span.tile-host', { text: hostPort(tile) })),
    versionBadge(tile),
    h('span.tile-status', null, h('span.dot', { 'aria-hidden': 'true' }), h('span.tile-state', { text: stateLabel(tile) })),
    newBadge(tile),
    moving.id === tile.id ? h('span.tile-edit', { 'aria-hidden': 'true' }, icon('move')) :
      app.editMode ? h('span.tile-edit', { 'aria-hidden': 'true' }, icon(isFound(tile) ? 'pin' : 'edit')) : null);
  el.addEventListener('click', function () {
    if (moving.id) return;
    if (app.editMode) { if (isFound(tile)) pinTile(tile); else tileEditor(tile); } else openTile(tile);
  });
  el.addEventListener('contextmenu', function (e) { e.preventDefault(); tileMenu(tile, function () { openTile(tile); }); });
  return h('div.tile-wrap', { 'data-wrap': tile.id, 'data-off': tile.state === 'offline' ? '1' : null }, el, app.editMode ? null : tileActions(tile));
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
  renderSummary();
}

function renderSummary(): void {
  const el = document.getElementById('summary');
  if (!el || !app.state) return;
  const c = countByState(app.state.tiles);
  el.textContent = t('summary.online', { n: c.online }) + (c.offline ? ' · ' + t('summary.offline', { n: c.offline }) : '');
}

function header(): HTMLElement {
  return h('header.top', null,
    h('div.brand', null, h('span.logo', { 'aria-hidden': 'true' }), h('h1', { text: 'ps5-dash' }),
      h('span#live.live', { 'data-mode': app.mode, title: t('live.' + app.mode) }, h('span.dot'), h('span.live-text', { text: t('live.' + app.mode) }))),
    h('span#summary.summary'),
    h('nav.actions', null,
      app.route === 'home' ? [
        scanButton(),
        h('button.btn.icon-btn', { type: 'button', 'data-nav': '', id: 'btn-add', 'aria-label': t('tile.add_title'), title: t('tile.add_title'), onClick: function () { tileEditor(null); } }, icon('plus'), h('span.lbl', { text: t('tile.add') })),
        h('button.btn.icon-btn', { type: 'button', 'data-nav': '', id: 'btn-edit', 'aria-pressed': String(app.editMode), title: t('edit.toggle'), onClick: function () { app.editMode = !app.editMode; app.render(); focusEl(document.getElementById('btn-edit')); } }, icon('edit'), h('span.lbl', { text: app.editMode ? t('edit.done') : t('edit.toggle') })),
        h('button.btn.icon-btn', { type: 'button', 'data-nav': '', id: 'btn-settings', title: t('settings.title'), onClick: function () { app.go('settings'); } }, icon('gear'), h('span.lbl', { text: t('settings.title') })),
      ] : h('button.btn.icon-btn', { type: 'button', 'data-nav': '', id: 'btn-back', onClick: function () { app.go('home'); } }, icon('back'), h('span.lbl', { text: t('common.back') }))));
}

function notices(): HTMLElement | null {
  const s = app.state;
  if (!s || !s.notices.length) return null;
  return h('div.notices', { role: 'status' }, s.notices.map(function (n) {
    const k = 'notice.' + n.code;
    return h('div.notice', { 'data-code': n.code }, h('strong', { text: has(k) ? t(k) : n.code }), n.detail ? h('span', { text: ' — ' + n.detail }) : null);
  }));
}

function home(): HTMLElement {
  const s = app.state!;
  const tiles = visibleTiles(s);
  if (!tiles.length) {
    return h('section.empty', null, h('p', { text: s.tiles.length ? t('home.all_hidden') : t('home.empty') }),
      h('button.btn.primary', { type: 'button', 'data-nav': '', onClick: function () { tileEditor(null); } }, icon('plus'), h('span', { text: t('tile.add_title') })));
  }
  const groups = (s.groups || []).slice().sort(function (a, b) { return a.order - b.order; });
  const known: { [id: string]: Group } = {};
  groups.forEach(function (g) { known[g.id] = g; });
  const loose = tiles.filter(function (x) { return !x.groupId || !known[x.groupId]; });
  const grid = function (list: Tile[], gid: string | null) {
    return h('div.grid', { 'data-size': s.settings.tile_size, 'data-group-grid': gid || '', 'aria-label': t('home.tiles') }, list.map(tileEl));
  };
  const inact = inactiveTiles(s);
  const inactEl = inact.length ? h('details.inactive', null, h('summary', { 'data-nav': '', text: t('disc.inactive', { n: inact.length }) }),
    h('div.grid', { 'data-size': s.settings.tile_size }, inact.map(tileEl))) : null;
  if (!groups.length) return h('section.tiles', null, grid(tiles, null), inactEl);
  return h('section.tiles', null,
    loose.length || app.editMode ? grid(loose, null) : null,
    groups.map(function (g) {
      const list = tiles.filter(function (x) { return x.groupId === g.id; });
      if (!list.length && !app.editMode) return null;
      return h('section.group', { 'data-group': g.id }, h('h2.group-title', { text: groupName(g) }), grid(list, g.id));
    }),
    inactEl);
}


function settingsPage(): HTMLElement {
  const s = app.state!, st = s.settings, srv = s.server;
  const card = function (title: string, ...rows: HTMLElement[]) { return h('section.card', null, h('h2', { text: title }), rows); };
  const row = function (label: string, ctl: HTMLElement) { return h('div.set-row', null, h('span.set-label', { text: label }), ctl); };
  const iv = h('input', { type: 'number', 'data-nav': '', min: '2', max: '300', value: String(st.health_interval_s), id: 'set-interval' }) as HTMLInputElement;
  iv.addEventListener('change', function () { const v = parseInt(iv.value, 10); if (v >= 2 && v <= 300) save({ health_interval_s: v }); });
  const fileIn = h('input', { type: 'file', accept: 'application/json,.json', 'data-nav': '', id: 'set-import' }) as HTMLInputElement;
  fileIn.addEventListener('change', function () {
    const f = fileIn.files && fileIn.files[0];
    if (!f) return;
    const r = new FileReader();
    r.onload = function () {
      let cfg: unknown;
      try { cfg = JSON.parse(String(r.result)); } catch (e) { toast(t('err.invalid_json'), 'error'); return; }
      api.importConfig(cfg).then(function () { toast(t('settings.imported')); app.refresh(); }, function (e) { toast(errText(e), 'error'); });
    };
    r.readAsText(f);
  });
  return h('div.settings', null,
    card(t('settings.appearance'),
      row(t('settings.lang'), segmented('lang', [{ value: 'auto', label: t('settings.auto') }, { value: 'en', label: 'English' }, { value: 'ru', label: 'Русский' }], st.lang, function (v) { save({ lang: v as Settings['lang'] }); })),
      row(t('settings.theme'), segmented('theme', [{ value: 'dark', label: t('settings.dark') }, { value: 'light', label: t('settings.light') }, { value: 'auto', label: t('settings.auto') }], st.theme, function (v) { save({ theme: v as Settings['theme'] }); })),
      row(t('settings.accent'), accentRow(st)),
      row(t('settings.tile_size'), segmented('size', [{ value: 's', label: 'S' }, { value: 'm', label: 'M' }, { value: 'l', label: 'L' }], st.tile_size, function (v) { save({ tile_size: v as Settings['tile_size'] }); }))),
    backgroundCard(),
    headerCard(),
    card(t('settings.tiles'),
      row(t('settings.show_offline'), segmented('offline', [{ value: '1', label: t('common.yes') }, { value: '0', label: t('common.no') }], st.show_offline ? '1' : '0', function (v) { save({ show_offline: v === '1' }); })),
      row(t('settings.interval'), iv)),
    discoverySettings(row, function (name, on, cb) { return segmented(name, [{ value: '1', label: t('common.yes') }, { value: '0', label: t('common.no') }], on ? '1' : '0', function (v) { cb(v === '1'); }); }, save),
    groupsCard(),
    pmCard(),
    card(t('settings.system'),
      row(t('settings.export'), h('a.btn', { href: '/api/v1/export', download: 'ps5-dash-config.json', 'data-nav': '' }, h('span', { text: t('settings.download') }))),
      row(t('settings.import'), fileIn),
      row(t('settings.diag'), h('a.btn', { href: '/api/v1/diag', download: 'ps5-dash-diag.json', 'data-nav': '' }, h('span', { text: t('settings.download') })))),
    card(t('settings.about'),
      h('dl.about', null,
        h('dt', { text: t('about.version') }), h('dd', { text: srv.version }),
        h('dt', { text: t('about.port') }), h('dd', { text: String(srv.port) + (srv.fallback_port ? ' (' + t('about.fallback', { port: srv.base_port }) + ')' : '') }),
        h('dt', { text: t('about.platform') }), h('dd', { text: srv.platform }),
        h('dt', { text: t('about.signatures') }), h('dd', { text: String(srv.signatures) }),
        h('dt', { text: t('about.lang') }), h('dd', { text: getLang() }))));
}

export function renderApp(root: HTMLElement): void {
  const focusedId = document.activeElement ? (document.activeElement as HTMLElement).id || (document.activeElement as HTMLElement).getAttribute('data-tile') : null;
  clear(root);
  root.appendChild(header());
  const n = notices();
  if (n) root.appendChild(n);
  if (!app.state) { root.appendChild(h('p.loading', { text: t('home.loading') })); return; }
  root.appendChild(h('main', null, app.route === 'settings' ? settingsPage() : home()));
  renderSummary();
  if (focusedId) {
    const el = document.getElementById(focusedId) || document.querySelector('[data-tile="' + focusedId.replace(/"/g, '') + '"]');
    if (el) (el as HTMLElement).focus();
  }
}

export function setLiveMode(m: string): void {
  const el = document.getElementById('live');
  if (!el) return;
  el.setAttribute('data-mode', m);
  el.title = t('live.' + m);
  const tx = el.querySelector('.live-text');
  if (tx) tx.textContent = t('live.' + m);
}
