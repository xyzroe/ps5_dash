// SPDX-License-Identifier: GPL-3.0-or-later
// Payload Manager in the UI: launch / stop buttons on tiles (the server decides which are shown), a slot chooser
// when several copies are installed, task progress from SSE "task", toasts by error code, the settings card.
import { api, ApiError } from './api';
import { app, errText, toast } from './app';
import { closeModal, confirmDialog, openModal } from './dialog';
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
  if (ev.status === 'done') toast(ev.action === 'stop' ? t('pm.stopped', { name: name }) : t('pm.launched', { name: name }));
  else toast(name + ': ' + pmErrText(ev.code || 'internal_error'), 'error');
  redraw(ev.tile);
  app.refresh();
}

export function runLaunch(tile: Tile, slot?: string): void {
  const pm = tile.pm;
  if (!slot && pm && pm.slots.length > 1) { chooseSlot(tile); return; }
  api.launch(tile.id, slot).then(function () {
    tasks[tile.id] = { action: 'launch', elapsed: 0 };
    toast(t('pm.launching', { name: pickName(tile.name, tile.id) }));
  }, function (e) {
    if (e instanceof ApiError && e.code === 'ambiguous_slot') { chooseSlot(tile); return; }
    toast(e instanceof ApiError ? pmErrText(e.code) : errText(e), 'error');
  });
}

/** "Stop": confirmation (Cross = stop, Circle = cancel), then the server ends the payload's process */
export function stopTile(tile: Tile): void {
  const nm = pickName(tile.name, tile.id);
  confirmDialog(t('pm.stop_q', { name: nm }), t('pm.stop'), function () {
    api.stop(tile.id).then(function (r) { if (!r.data.stopping) toast(t('pm.stopped', { name: nm })); app.refresh(); },
      function (e) { toast(nm + ': ' + (e instanceof ApiError ? pmErrText(e.code) : errText(e)), 'error'); });
  });
}

function chooseSlot(tile: Tile): void {
  const pm = tile.pm;
  if (!pm) return;
  const body = h('div.menu', null, pm.slots.map(function (s) {
    return h('button.btn.menu-item', { type: 'button', 'data-nav': '', onClick: function () { closeModal(); runLaunch(tile, s.slot); } },
      h('span', { text: s.kind === 'local' ? t('pm.local') : s.slot.split('/')[0] + ' · ' + s.slot.split('@')[0].split('/').pop() }));
  }));
  openModal(t('pm.choose_slot'), body, [h('button.btn.ghost', { type: 'button', 'data-nav': '', onClick: function () { closeModal(); }, text: t('common.close') })]);
}

/** buttons under a tile: shown only if the server allows the action (launch hidden while running, stop only then) */
export function tileActions(tile: Tile): HTMLElement | null {
  const run = tasks[tile.id] || (tile.pm && tile.pm.task ? { action: tile.pm.task, elapsed: 0 } : null);
  if (run) return h('div.tile-actions', null, h('span.tile-task', { role: 'status', text: t('pm.launching_s', { s: run.elapsed }) }));
  if (!tile.actions.launch && !tile.actions.stop) return null;
  return h('div.tile-actions', null,
    tile.actions.launch ? h('button.btn.small.primary', { type: 'button', 'data-nav': '', 'data-act': 'launch', 'data-for': tile.id,
      onClick: function () { runLaunch(tile); } }, icon('play'), h('span', { text: t('pm.launch') })) : null,
    tile.actions.stop ? h('button.btn.small', { type: 'button', 'data-nav': '', 'data-act': 'stop', 'data-for': tile.id,
      onClick: function () { stopTile(tile); } }, icon('stop'), h('span', { text: t('pm.stop') })) : null);
}

/** settings card: status and a hint when the API is off (status is re-read by the server on its own) */
export function pmCard(): HTMLElement {
  const p = app.state!.pldmgr;
  const status = !p.checked ? t('pm.state.checking') : p.available ? t('pm.state.ok', { v: p.version || '?' }) : pmErrText(p.error || 'pm_unavailable');
  return h('section.card#card-pm', null, h('h2', { text: 'Payload Manager' }),
    h('div.set-row', null, h('span.set-label', { text: t('pm.status') }), h('span', { 'data-pm-state': p.available ? 'ok' : p.error || 'checking', text: status })),
    !p.available && p.checked ? h('p.hint', { text: p.error === 'pm_api_disabled' ? t('pm.hint_api') : p.error === 'pm_too_old' ? t('pm.hint_old') : t('pm.hint_missing') }) : null);
}
