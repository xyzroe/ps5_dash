// SPDX-License-Identifier: GPL-3.0-or-later
// Own dialogs (no alert/confirm/native select: the console browser renders them badly): modal with a focus trap
// (data-nav-scope), tile editor, tile menu, confirm. Escape / Circle closes the top dialog.
import { api } from './api';
import { app, errText, toast } from './app';
import { pinTile } from './discovery';
import { h, icon } from './h';
import { focusEl, focusFirst } from './nav';
import { getLang, pickName, t } from './i18n';
import { CheckType, Tile, TileInput } from './types';
import { chooseGroup, iconPicker } from './custom';
import { tileIcon } from './icons';
import { startMove } from './order';
import { runAction } from './pm';

const stack: { el: HTMLElement; prev: Element | null }[] = [];

export function openModal(title: string, body: HTMLElement, actions: HTMLElement[]): HTMLElement {
  const prev = document.activeElement;
  const dlg = h('div.modal', { role: 'dialog', 'aria-modal': 'true', 'aria-label': title, 'data-nav-scope': '' },
    h('div.modal-card', null, h('h2', { text: title }), body, h('div.modal-actions', null, actions)));
  dlg.addEventListener('click', function (e) { if (e.target === dlg) closeModal(); });
  document.body.appendChild(dlg);
  stack.push({ el: dlg, prev: prev });
  setTimeout(focusFirst, 0);
  return dlg;
}

export function closeModal(): boolean {
  const top = stack.pop();
  if (!top) return false;
  if (top.el.parentNode) top.el.parentNode.removeChild(top.el);
  if (top.prev && document.body.contains(top.prev)) focusEl(top.prev as HTMLElement);
  return true;
}
export function modalOpen(): boolean { return stack.length > 0; }

function btn(label: string, cls: string, onClick: () => void, ic?: string): HTMLElement {
  return h('button.btn' + cls, { type: 'button', 'data-nav': '', onClick: onClick }, ic ? icon(ic) : null, h('span', { text: label }));
}

/** segmented control instead of <select>: D-pad friendly; returns element with .value getter */
export function segmented(name: string, options: { value: string; label: string }[], value: string, onChange?: (v: string) => void): HTMLElement & { value: string } {
  const wrap = h('div.seg', { role: 'radiogroup', 'data-name': name }) as HTMLElement & { value: string };
  wrap.value = value;
  options.forEach(function (o) {
    const b = h('button.seg-item', { type: 'button', role: 'radio', 'data-nav': '', 'data-value': o.value, 'aria-checked': String(o.value === value), text: o.label });
    b.addEventListener('click', function () {
      wrap.value = o.value;
      const all = wrap.querySelectorAll('.seg-item');
      for (let i = 0; i < all.length; i++) all[i].setAttribute('aria-checked', String(all[i] === b));
      if (onChange) onChange(o.value);
    });
    wrap.appendChild(b);
  });
  return wrap;
}

function field(label: string, input: HTMLElement, hint?: string): HTMLElement {
  return h('label.field', null, h('span.field-label', { text: label }), input, hint ? h('span.field-hint', { text: hint }) : null);
}

export function confirmDialog(text: string, okLabel: string, onOk: () => void): void {
  openModal(t('confirm.title'), h('p', { text: text }), [
    btn(t('common.cancel'), '.ghost', function () { closeModal(); }),
    btn(okLabel, '.danger', function () { closeModal(); onOk(); }),
  ]);
}

/** add (tile = null) or edit a manual tile */
export function tileEditor(tile: Tile | null): void {
  const lang = getLang();
  const name = h('input', { type: 'text', 'data-nav': '', maxlength: '64', value: tile ? pickName(tile.name, '') : '', placeholder: t('tile.name_ph') }) as HTMLInputElement;
  const url = h('input', { type: 'url', 'data-nav': '', maxlength: '255', value: tile ? tile.url : 'http://{host}:', placeholder: 'http://{host}:8080/' }) as HTMLInputElement;
  const ctype = segmented('check', [{ value: 'http', label: 'HTTP' }, { value: 'tcp', label: 'TCP' }, { value: 'none', label: t('tile.check_none') }],
    tile ? tile.check.type : 'http');
  const port = h('input', { type: 'number', 'data-nav': '', min: '1', max: '65535', value: tile && tile.check.port ? String(tile.check.port) : '', placeholder: t('tile.port_ph') }) as HTMLInputElement;
  const path = h('input', { type: 'text', 'data-nav': '', maxlength: '127', value: tile ? tile.check.path : '/' }) as HTMLInputElement;
  const err = h('p.form-error', { role: 'alert' });
  let iconVal: string | null = tile ? tile.icon : null;
  const iconBtn = h('button.btn.icon-pick', { type: 'button', 'data-nav': '', id: 'tile-icon' });
  const drawIcon = function () {
    while (iconBtn.firstChild) iconBtn.removeChild(iconBtn.firstChild);
    iconBtn.appendChild(tileIcon(iconVal, name.value || '?', tile ? tile.signatureId : null));
    iconBtn.appendChild(h('span', { text: t('icon.change') }));
  };
  drawIcon();
  iconBtn.addEventListener('click', function () { iconPicker(iconVal, function (v) { iconVal = v; drawIcon(); }); });
  const pmId = h('input', { type: 'text', 'data-nav': '', maxlength: '47', value: tile && tile.pm_id ? tile.pm_id : '', placeholder: 'ftpsrv', id: 'tile-pm' }) as HTMLInputElement;
  const body = h('div.form', null,
    field(t('tile.name'), name), field(t('tile.url'), url, t('tile.url_hint')),
    field(t('icon.title'), iconBtn),
    field(t('tile.check'), ctype), h('div.row2', null, field(t('tile.port'), port, t('tile.port_hint')), field(t('tile.path'), path)),
    !tile || tile.source === 'manual' ? field(t('tile.pm_id'), pmId, t('tile.pm_id_hint')) : null, err);

  function save() {
    const nm: { [k: string]: string } = {};
    if (tile && tile.name) for (const k in tile.name) nm[k] = tile.name[k];
    nm[lang] = name.value.trim();
    if (!nm.en) nm.en = nm[lang];
    const input: TileInput = { name: nm, url: url.value.trim(), check: { type: ctype.value as CheckType, path: path.value.trim() || '/' } };
    if (port.value) input.check!.port = parseInt(port.value, 10);
    input.icon = iconVal;
    if (!tile || tile.source === 'manual') input.pm_id = pmId.value.trim() || null;
    if (!name.value.trim()) { err.textContent = t('tile.err_name'); focusEl(name); return; }
    const p = tile ? api.patchTile(tile.id, input) : api.addTile(input);
    p.then(function () { closeModal(); toast(tile ? t('tile.saved') : t('tile.added')); app.refresh(); },
      function (e) { err.textContent = errText(e); });
  }
  const actions = [btn(t('common.cancel'), '.ghost', function () { closeModal(); })];
  if (tile) actions.unshift(btn(t('tile.delete'), '.danger', function () { deleteTile(tile, true); }, 'trash'));
  actions.push(btn(t('common.save'), '.primary', save, 'check'));
  const dlg = openModal(tile ? t('tile.edit_title') : t('tile.add_title'), body, actions);
  dlg.addEventListener('keydown', function (e: KeyboardEvent) { if (e.key === 'Enter' && (e.target as HTMLElement).tagName === 'INPUT') { e.preventDefault(); save(); } });
}

export function deleteTile(tile: Tile, fromEditor: boolean): void {
  confirmDialog(t('tile.delete_q', { name: pickName(tile.name, tile.id) }), t('tile.delete'), function () {
    api.deleteTile(tile.id).then(function () {
      if (fromEditor) closeModal();
      toast(t('tile.deleted')); app.refresh();
    }, function (e) { toast(errText(e), 'error'); });
  });
}

/** Square / F2 / long press on a tile */
export function tileMenu(tile: Tile, open: () => void): void {
  const body = h('div.menu', null,
    tile.actions.open ? btn(t('tile.open'), '.menu-item', function () { closeModal(); open(); }) : null,
    tile.actions.pin ? btn(t('disc.pin'), '.menu-item', function () { closeModal(); pinTile(tile); }, 'pin') : null,
    tile.actions.launch ? btn(t('pm.launch'), '.menu-item', function () { closeModal(); runAction(tile, 'launch'); }, 'play') : null,
    tile.actions.update ? btn(t('pm.update'), '.menu-item', function () { closeModal(); runAction(tile, 'update'); }, 'download') : null,
    tile.actions.pin ? null : btn(t('order.move'), '.menu-item', function () { closeModal(); startMove(tile.id); }, 'move'),
    tile.actions.pin ? null : btn(t('group.choose'), '.menu-item', function () { closeModal(); chooseGroup(tile.id); }, 'folder'),
    tile.actions.pin ? null : btn(t('tile.edit'), '.menu-item', function () { closeModal(); tileEditor(tile); }, 'edit'),
    tile.actions.pin ? null : btn(t('tile.delete'), '.menu-item.danger-text', function () { closeModal(); deleteTile(tile, false); }, 'trash'));
  openModal(pickName(tile.name, tile.id), body, [btn(t('common.close'), '.ghost', function () { closeModal(); })]);
}
