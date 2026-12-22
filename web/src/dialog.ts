// SPDX-License-Identifier: GPL-3.0-or-later
// Own dialogs (no alert/confirm/native select: the console browser renders them badly): modal with a focus trap
// (data-nav-scope), tile editor, tile menu, confirm, list chooser. Escape / Circle closes the top dialog.
import { api } from './api';
import { app, errText, toast } from './app';
import { clear as clearEl, h, icon } from './h';
import { focusEl, focusFirst } from './nav';
import { getLang, pickName, t } from './i18n';
import { CheckType, Tile, TileInput } from './types';
import { iconPicker } from './custom';
import { tileIcon } from './icons';
import { startMove } from './order';
import { runLaunch, stopTile } from './pm';
import { buildUrl, splitUrl, tileName } from './store';

const stack: { el: HTMLElement; prev: Element | null }[] = [];

export function openModal(title: string, body: HTMLElement, actions: HTMLElement[]): HTMLElement {
  const prev = document.activeElement;
  const dlg = h('div.modal', { role: 'dialog', 'aria-modal': 'true', 'aria-label': title, 'data-nav-scope': '' },
    h('div.modal-card', null, h('h2', { text: title }), body, h('div.modal-actions', null, actions)));
  dlg.addEventListener('click', function (e) { if (e.target === dlg) closeModal(); });
  document.body.appendChild(dlg);
  stack.push({ el: dlg, prev: prev });
  setTimeout(function () {
    if (!document.body.contains(dlg) || dlg.contains(document.activeElement)) return;
    const f = dlg.querySelector('[data-first]') as HTMLElement | null;
    if (f) focusEl(f); else focusFirst();
  }, 0);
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

/** question before an action. The focus starts on the action (Cross = do it, Circle = back); with danger (something is
 *  lost for good) it starts on Cancel and the button is red */
export function confirmDialog(text: string, okLabel: string, onOk: () => void, danger?: boolean): void {
  const no = btn(t('common.cancel'), '.ghost', function () { closeModal(); });
  const yes = btn(okLabel, danger ? '.danger' : '.primary', function () { closeModal(); onOk(); });
  (danger ? no : yes).setAttribute('data-first', '');
  openModal(okLabel, h('p', { text: text }), [no, yes]);
}

/** list of choices in its own dialog (D-pad friendly instead of <select>) */
export function listChooser(title: string, items: { value: string | null; label: string; hint?: string }[], current: string | null,
  onPick: (v: string | null) => void): void {
  openModal(title, h('div.menu.chooser', { role: 'radiogroup' }, items.map(function (it) {
    return h('button.btn.menu-item', { type: 'button', 'data-nav': '', role: 'radio', 'aria-checked': String(it.value === current),
      onClick: function () { closeModal(); onPick(it.value); } }, h('span', { text: it.label }), it.hint ? h('span.muted.chooser-hint', { text: it.hint }) : null);
  })), [btn(t('common.close'), '.ghost', function () { closeModal(); })]);
}

/** add (tile = null) or edit any tile. Address/scheme are not asked (host = {host}, the scheme comes from the signature /
 *  the existing url). Only what was changed is sent: a found service keeps its own name, icon and address. */
export function tileEditor(tile: Tile | null): void {
  const lang = getLang();
  const st = app.state!;
  const u = splitUrl(tile ? tile.url : '');
  const port0 = tile ? (u.port || (tile.check.port || 0)) : 0;
  const name = h('input', { type: 'text', 'data-nav': '', maxlength: '64', value: tile ? tileName(tile) : '', placeholder: t('tile.name_ph'), id: 'tile-name' }) as HTMLInputElement;
  const port = h('input', { type: 'number', 'data-nav': '', min: '1', max: '65535', value: port0 ? String(port0) : '', placeholder: '8080', id: 'tile-port' }) as HTMLInputElement;
  const path = h('input', { type: 'text', 'data-nav': '', maxlength: '127', value: tile ? u.path : '/', placeholder: '/', id: 'tile-path' }) as HTMLInputElement;
  const check0 = tile ? tile.check.type : 'http';
  const ctype = segmented('check', [{ value: 'http', label: t('tile.check_http') }, { value: 'none', label: t('tile.check_none') }], check0);
  const err = h('p.form-error', { role: 'alert' });
  // icon
  let iconVal: string | null = tile ? tile.icon : null;
  const iconBtn = h('button.btn.icon-pick', { type: 'button', 'data-nav': '', id: 'tile-icon' });
  const drawIcon = function () {
    clearEl(iconBtn);
    iconBtn.appendChild(tileIcon(iconVal, name.value || '?', tile ? tile.signatureId : null, tile ? tile.pm_icon : null, st.settings.icon_source));
    iconBtn.appendChild(h('span', { text: t('icon.change') }));
  };
  drawIcon();
  iconBtn.addEventListener('click', function () { iconPicker(iconVal, function (v) { iconVal = v; drawIcon(); }, !!(tile && tile.pm_icon)); });
  // group
  let groupVal: string | null = tile ? tile.groupId : null;
  const groupBtn = h('button.btn.chooser-btn', { type: 'button', 'data-nav': '', id: 'tile-group' });
  const groups = (st.groups || []).slice().sort(function (a, b) { return a.order - b.order; });
  const drawGroup = function () {
    const g = groups.filter(function (x) { return x.id === groupVal; })[0];
    groupBtn.textContent = g ? pickName(g.name, g.id) : t('group.ungrouped');
  };
  drawGroup();
  groupBtn.addEventListener('click', function () {
    const items: { value: string | null; label: string }[] = [{ value: null, label: t('group.ungrouped') }];
    groups.forEach(function (g) { items.push({ value: g.id, label: pickName(g.name, g.id) }); });
    listChooser(t('group.choose'), items,
      groupVal, function (v) { groupVal = v; drawGroup(); });
  });
  // Payload Manager binding: always shown, chosen from what PM can offer (its catalog), never typed
  const pm0 = tile && tile.pm_id ? tile.pm_id : null;
  let pmVal: string | null = pm0;
  const fromSig = !!(tile && tile.signatureId);
  const pmBtn = h('button.btn.chooser-btn', { type: 'button', 'data-nav': '', id: 'tile-pm' });
  let catalog: { id: string; name: string; installed: boolean }[] = [];
  const drawPm = function () {
    const c = catalog.filter(function (x) { return x.id === pmVal; })[0];
    pmBtn.textContent = pmVal ? (c ? c.name + ' (' + pmVal + ')' : pmVal) : fromSig ? t('tile.pm_auto') : t('tile.pm_none');
  };
  drawPm();
  const catP = api.pmCatalog().then(function (r) { catalog = r.data.payloads || []; drawPm(); }, function () { /* PM missing: list stays empty */ });
  pmBtn.addEventListener('click', function () { catP.then(choosePm); });
  function choosePm() {
    const items: { value: string | null; label: string; hint?: string }[] = [{ value: null, label: fromSig ? t('tile.pm_auto') : t('tile.pm_none') }];
    catalog.slice().sort(function (a, b) { return (b.installed ? 1 : 0) - (a.installed ? 1 : 0) || a.name.localeCompare(b.name); })
      .forEach(function (c) { items.push({ value: c.id, label: c.name, hint: c.installed ? t('tile.pm_installed') : c.id }); });
    if (catalog.length === 0) items.push({ value: pmVal, label: pmVal || '—', hint: t('tile.pm_no_catalog') });
    listChooser(t('tile.pm_id'), items, pmVal, function (v) { pmVal = v; drawPm(); });
  }
  // rarely needed: folded away
  const more = h('div.form-more', { hidden: true }, field(t('tile.pm_id'), pmBtn, t('tile.pm_id_hint')), field(t('tile.check'), ctype, t('tile.check_hint')),
    tile && tile.edited ? btn(t('tile.reset'), '', function () { resetTile(tile); }, 'refresh') : null);
  const moreBtn = h('button.btn.ghost.more-btn', { type: 'button', 'data-nav': '', id: 'tile-more', 'aria-expanded': 'false', onClick: function () {
    const open = more.hasAttribute('hidden');
    if (open) more.removeAttribute('hidden'); else more.setAttribute('hidden', '');
    moreBtn.setAttribute('aria-expanded', String(open));
  } }, h('span', { text: t('tile.more') }), icon('down'));
  const body = h('div.form', null,
    field(t('tile.name'), name),
    h('div.row2', null, field(t('tile.port'), port), field(t('tile.path'), path)),
    h('div.row2', null, field(t('icon.title'), iconBtn), groups.length ? field(t('tile.group'), groupBtn) : null),
    moreBtn, more, err);

  function save() {
    const nm = name.value.trim();
    if (!nm) { err.textContent = t('tile.err_name'); focusEl(name); return; }
    const pn = parseInt(port.value, 10);
    if (!(pn >= 1 && pn <= 65535)) { err.textContent = t('tile.err_port'); focusEl(port); return; }
    const pth = path.value.trim() || '/';
    if (pth.charAt(0) !== '/' || /\s/.test(pth)) { err.textContent = t('tile.err_path'); focusEl(path); return; }
    const input: TileInput = {};
    if (!tile || nm !== tileName(tile)) {
      const names: { [k: string]: string } = {};
      if (tile && tile.name) for (const k in tile.name) names[k] = tile.name[k];
      names[lang] = nm;
      if (!names.en) names.en = nm;
      input.name = names;
    }
    const where = !tile || pn !== port0 || pth !== u.path;
    if (where) {
      input.url = buildUrl(tile ? u.scheme : 'http', tile ? u.host : '{host}', pn, pth);
      input.check = { type: ctype.value as CheckType, port: pn, path: pth };
    } else if (ctype.value !== check0) input.check = { type: ctype.value as CheckType, port: pn, path: tile!.check.path || '/' };
    if (!tile || iconVal !== tile.icon) input.icon = iconVal;
    if (!tile || groupVal !== tile.groupId) input.groupId = groupVal;
    if (!tile || pmVal !== pm0) input.pm_id = pmVal;
    if (tile && !Object.keys(input).length) { closeModal(); return; }
    const p: Promise<unknown> = tile ? api.patchTile(tile.id, input) : api.addTile(input);
    p.then(function () { closeModal(); toast(tile ? t('tile.saved') : t('tile.added')); app.refresh(); },
      function (e) { err.textContent = errText(e); });
  }
  const actions = [btn(t('common.cancel'), '.ghost', function () { closeModal(); })];
  actions.push(btn(t('common.save'), '.primary', save));
  const dlg = openModal(tile ? t('tile.edit_title') : t('tile.add_title'), body, actions);
  dlg.addEventListener('keydown', function (e: KeyboardEvent) { if (e.key === 'Enter' && (e.target as HTMLElement).tagName === 'INPUT') { e.preventDefault(); save(); } });
}

function removed(p: Promise<unknown>, msg: string): void {
  p.then(function () { toast(msg); app.refresh(); }, function (e) { toast(errText(e), 'error'); });
}

export function deleteTile(tile: Tile): void {
  confirmDialog(t('tile.delete_q', { name: tileName(tile) }), t('tile.delete'), function () {
    removed(api.deleteTile(tile.id), t('tile.deleted'));
  }, true);
}

export function hideTile(tile: Tile): void {
  confirmDialog(t('tile.hide_q', { name: tileName(tile) }), t('tile.hide'), function () {
    removed(api.patchTile(tile.id, { hidden: true }), t('tile.hidden'));
  });
}

/** drops the user's changes of a found service */
function resetTile(tile: Tile): void {
  confirmDialog(t('tile.reset_q', { name: tileName(tile) }), t('tile.reset'), function () {
    closeModal();
    removed(api.deleteTile(tile.id), t('tile.saved'));
  }, true);
}

/** every action of a tile (the "More" button, Square, right click); the same list for all tiles */
export function tileMenu(tile: Tile, open: () => void): void {
  const item = function (label: string, ic: string, fn: () => void, cls?: string) {
    return btn(label, '.menu-item' + (cls || ''), function () { closeModal(); fn(); }, ic);
  };
  const body = h('div.menu', null,
    tile.actions.open ? item(t('tile.open'), 'next', open) : null,
    tile.actions.launch ? item(t('pm.launch'), 'play', function () { runLaunch(tile); }) : null,
    tile.actions.stop ? item(t('pm.stop'), 'stop', function () { stopTile(tile); }) : null,
    item(t('tile.edit'), 'edit', function () { tileEditor(tile); }),
    tile.kind === 'unknown' ? null : item(t('order.move'), 'move', function () { startMove(tile.id); }),
    tile.actions.hide ? item(t('tile.hide'), 'hide', function () { hideTile(tile); }) : null,
    tile.actions.delete ? item(t('tile.delete'), 'trash', function () { deleteTile(tile); }, '.danger-text') : null);
  openModal(tileName(tile), body, [btn(t('common.close'), '.ghost', function () { closeModal(); })]);
}
