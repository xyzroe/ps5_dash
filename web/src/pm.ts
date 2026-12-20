// SPDX-License-Identifier: GPL-3.0-or-later
// Payload Manager in the UI: launch/update buttons on tiles (the server decides which are shown), a slot chooser
// when several copies are installed, task progress from SSE "task", toasts by error code, the settings card.
import { api, ApiError } from './api';
import { app, errText, toast } from './app';
import { closeModal, openModal } from './dialog';
import { h, icon } from './h';
import { has, pickName, t } from './i18n';
import { TaskEvent, Tile } from './types';

// i18n-dynamic: pm.err. pm.state.
/** running tasks by tile id (from SSE; state.pldmgr.tasks after a reload) */
export const tasks: { [tile: string]: { action: string; elapsed: number } } = {};

export function pmErrText(code: string): string {
  const k = 'pm.err.' + code;
  return has(k) ? t(k) : t('pm.err.generic', { code: code });
}

function tileName(id: string): string {
  const tl = app.state && app.state.tiles.filter(function (x) { return x.id === id; })[0];
  return tl ? pickName(tl.name, tl.id) : id;
}

/** SSE task event -> progress on the tile, toast with the result */
export function onTask(ev: TaskEvent, redraw: (tileId: string) => void): void {
  if (ev.status === 'running') { tasks[ev.tile] = { action: ev.action, elapsed: ev.elapsed_s }; redraw(ev.tile); return; }
  delete tasks[ev.tile];
  const name = tileName(ev.tile);
  if (ev.status === 'done') {
    if (ev.action === 'launch') toast(t('pm.launched', { name: name }));
    else if (ev.updated) toast(t('pm.updated', { name: name, version: ev.version || '' }));
    else toast(t('pm.up_to_date', { name: name }));
  } else toast(name + ': ' + pmErrText(ev.code || 'internal_error'), 'error');
  redraw(ev.tile);
  app.refresh();
}

export function runAction(tile: Tile, action: 'launch' | 'update', slot?: string): void {
  const pm = tile.pm;
  if (!slot && pm && pm.slots.length > 1) { chooseSlot(tile, action); return; }
  api.tileAction(tile.id, action, slot).then(function () {
    tasks[tile.id] = { action: action, elapsed: 0 };
    const nm = pickName(tile.name, tile.id);
    toast(action === 'launch' ? t('pm.launching', { name: nm }) : t('pm.updating', { name: nm }));
  }, function (e) {
    if (e instanceof ApiError && e.code === 'ambiguous_slot') { chooseSlot(tile, action); return; }
    toast(e instanceof ApiError ? pmErrText(e.code) : errText(e), 'error');
  });
}

function chooseSlot(tile: Tile, action: 'launch' | 'update'): void {
  const pm = tile.pm;
  if (!pm) return;
  const body = h('div.menu', null, pm.slots.map(function (s) {
    const ver = s.installed_version || t('pm.local');
    const can = action === 'launch' || (s.update_available && s.updatable);
    return h('button.btn.menu-item', { type: 'button', 'data-nav': '', disabled: can ? null : 'disabled',
      onClick: function () { closeModal(); runAction(tile, action, s.slot); } },
      h('span', { text: ver + ' · ' + (s.kind === 'local' ? t('pm.local') : s.slot.split('/')[0]) +
        (s.update_available && s.latest_version ? ' → ' + s.latest_version : '') }));
  }));
  openModal(t('pm.choose_slot'), body, [h('button.btn.ghost', { type: 'button', 'data-nav': '', onClick: function () { closeModal(); }, text: t('common.close') })]);
}

/** buttons under a tile: shown only if the server allows the action (launch hidden while running) */
export function tileActions(tile: Tile): HTMLElement | null {
  const run = tasks[tile.id] || (tile.pm && tile.pm.task ? { action: tile.pm.task, elapsed: 0 } : null);
  if (run) return h('div.tile-actions', null, h('span.tile-task', { role: 'status', text: run.action === 'update' ? t('pm.updating_s', { s: run.elapsed }) : t('pm.launching_s', { s: run.elapsed }) }));
  if (!tile.actions.launch && !tile.actions.update) return null;
  return h('div.tile-actions', null,
    tile.actions.launch ? h('button.btn.small.primary', { type: 'button', 'data-nav': '', 'data-act': 'launch', 'data-for': tile.id,
      onClick: function () { runAction(tile, 'launch'); } }, icon('play'), h('span', { text: t('pm.launch') })) : null,
    tile.actions.update ? h('button.btn.small', { type: 'button', 'data-nav': '', 'data-act': 'update', 'data-for': tile.id,
      onClick: function () { runAction(tile, 'update'); } }, icon('download'),
      h('span', { text: tile.pm && tile.pm.latest_version ? t('pm.update_to', { v: tile.pm.latest_version }) : t('pm.update') })) : null);
}

/** settings card: status, hint when the API is off, "check for updates" */
export function pmCard(): HTMLElement {
  const p = app.state!.pldmgr;
  const status = !p.checked ? t('pm.state.checking') : p.available ? t('pm.state.ok', { v: p.version || '?' }) : pmErrText(p.error || 'pm_unavailable');
  const when = p.refreshed_at ? new Date(p.refreshed_at * 1000).toLocaleTimeString() : '—';
  const btn = h('button.btn', { type: 'button', 'data-nav': '', id: 'pm-refresh', disabled: p.refreshing || !p.available ? 'disabled' : null,
    onClick: function () {
      api.pmRefresh().then(function () { toast(t('pm.refresh_started')); app.refresh(); }, function (e) { toast(e instanceof ApiError ? pmErrText(e.code) : errText(e), 'error'); });
    } }, icon('refresh'), h('span', { text: p.refreshing ? t('pm.refreshing') : t('pm.refresh') }));
  return h('section.card#card-pm', null, h('h2', { text: 'Payload Manager' }),
    h('div.set-row', null, h('span.set-label', { text: t('pm.status') }), h('span', { 'data-pm-state': p.available ? 'ok' : p.error || 'checking', text: status })),
    !p.available && p.checked ? h('p.hint', { text: p.error === 'pm_api_disabled' ? t('pm.hint_api') : p.error === 'pm_too_old' ? t('pm.hint_old') : t('pm.hint_missing') }) : null,
    h('div.set-row', null, h('span.set-label', { text: t('pm.last_check', { time: when }) }), btn));
}
