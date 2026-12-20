// SPDX-License-Identifier: GPL-3.0-or-later
// File picker on the console's disks (docs/M4-NOTES.md, ux3): the PS5 browser has no working <input type=file> and no
// downloads, so the server lists the disks (GET /api/v1/fs) for every file the app needs: background and own icon
// (open picture), config import (open .json) and export (save: folder + name). One component for all of them.
// Every row is a real <button> (Cross only produces a native click, no keydown); the focused picture gets a preview
// (one image at a time: full-size JPEGs in a list would be too heavy). Circle/Escape closes the dialog.
import { api } from './api';
import { errText, toast } from './app';
import { closeModal, openModal } from './dialog';
import { clear, h, icon } from './h';
import { focusEl, focusFirst } from './nav';
import { t } from './i18n';
import { FsList } from './types';

export function fmtSize(n: number): string {
  if (n < 1024) return n + ' B';
  if (n < 1024 * 1024) return Math.round(n / 1024) + ' KB';
  return (Math.round(n / 104857.6) / 10) + ' MB';
}

export type PickRow = { kind: 'up' | 'root' | 'dir' | 'file'; path: string; label: string; size?: number; tooBig?: boolean };

/** pure: rows of a listing (for tests) */
export function pickerRows(l: FsList, maxBytes: number): PickRow[] {
  const out: PickRow[] = [];
  if (l.roots) { l.roots.forEach(function (r) { out.push({ kind: 'root', path: r.path, label: r.path }); }); return out; }
  const base = l.path === '/' ? '' : (l.path || '');
  out.push({ kind: 'up', path: l.parent || '', label: '..' });
  (l.entries || []).forEach(function (e) {
    if (e.dir) out.push({ kind: 'dir', path: base + '/' + e.name, label: e.name });
    else out.push({ kind: 'file', path: base + '/' + e.name, label: e.name, size: e.size || 0, tooBig: (e.size || 0) > maxBytes });
  });
  return out;
}

/** pure: a file name the server accepts for an export ([A-Za-z0-9._-], *.json, no leading dot) */
export function exportNameOk(n: string): boolean {
  return /^[A-Za-z0-9_-][A-Za-z0-9._-]{0,58}\.json$/.test(n) && n.indexOf('..') < 0;
}

export interface PickOpts {
  kind: 'picture' | 'json';
  /** open: called with the chosen file; the promise keeps the dialog busy, a rejection is shown as a toast */
  onPick?: (path: string) => Promise<unknown>;
  /** save: a folder + file name instead of a file */
  save?: { name: string; onSave: (dir: string, name: string) => Promise<unknown> };
  maxBytes?: number;
}

/** the one file/folder picker on the console's disks (GET /api/v1/fs; whitelisted roots on the server). Every row is
 *  a real <button> (Cross only produces a native click); pictures get a preview on focus; Circle closes. */
export function pickConsole(o: PickOpts): void {
  const maxBytes = o.maxBytes || 512 * 1024;
  const where = h('p.picker-path');
  const list = h('div.picker-list', { role: 'listbox' });
  const prevImg = h('img.picker-img', { alt: '' }) as HTMLImageElement;
  const prevCap = h('p.hint.picker-cap', { text: t('picker.preview_hint') });
  const pics = o.kind === 'picture';
  const nameIn = o.save ? h('input', { type: 'text', 'data-nav': '', maxlength: '60', value: o.save.name, id: 'picker-name' }) as HTMLInputElement : null;
  const saveBtn = o.save ? h('button.btn.primary', { type: 'button', 'data-nav': '', id: 'picker-save', disabled: 'disabled' }, icon('download'), h('span', { text: t('picker.save_here') })) : null;
  const body = h('div.picker', null, where,
    h('div.picker-cols', null, list, pics ? h('div.picker-prev', null, prevImg, prevCap) : null),
    o.save ? h('div.picker-save', null, h('label.field', null, h('span.field-label', { text: t('picker.file_name') }), nameIn), saveBtn) : null);
  let timer: any = 0, busy = false, cur = '';

  function run(p: Promise<unknown>) {
    busy = true;
    p.then(function () { busy = false; }, function (e) { busy = false; toast(errText(e), 'error'); });
  }
  if (saveBtn && nameIn && o.save) {
    const sv = o.save;
    saveBtn.addEventListener('click', function () {
      const n = nameIn.value.trim();
      if (!cur || busy) return;
      if (!exportNameOk(n)) { toast(t('picker.bad_name'), 'error'); focusEl(nameIn); return; }
      run(sv.onSave(cur, n));
    });
  }
  function preview(path: string, label: string) {
    clearTimeout(timer);
    timer = setTimeout(function () {
      prevImg.src = '/api/v1/fs/file?path=' + encodeURIComponent(path);
      prevImg.style.visibility = 'visible';
      prevCap.textContent = label;
    }, 250);
  }
  function load(path: string) {
    cur = path;
    if (saveBtn) { if (path) saveBtn.removeAttribute('disabled'); else saveBtn.setAttribute('disabled', 'disabled'); }
    clear(list); where.textContent = path || t('picker.disks');
    list.appendChild(h('p.hint', { text: t('picker.loading') }));
    api.fsList(path, o.kind).then(function (r) { show(r.data); }, function (e) {
      clear(list);
      list.appendChild(h('p.hint.err', { text: errText(e) }));
      list.appendChild(h('button.btn.picker-row', { type: 'button', 'data-nav': '', onClick: function () { load(''); } }, icon('back'), h('span', { text: t('picker.disks') })));
      focusFirst();
    });
  }
  function show(l: FsList) {
    clear(list);
    const rows = pickerRows(l, maxBytes);
    if (l.roots && !rows.length) list.appendChild(h('p.hint', { text: t('picker.no_disks') }));
    rows.forEach(function (r) {
      const ic = r.kind === 'up' ? 'back' : r.kind === 'file' ? (pics ? 'image' : 'edit') : 'folder';
      const b = h('button.btn.picker-row', { type: 'button', 'data-nav': '', 'data-kind': r.kind, 'data-path': r.path, 'aria-disabled': r.tooBig ? 'true' : null,
        onClick: function () {
          if (r.kind !== 'file') { load(r.path); return; }
          if (nameIn) { nameIn.value = r.label; focusEl(nameIn); return; }     /* save: an existing file = its name */
          if (r.tooBig) { toast(t('upload.too_large', { kb: Math.round(maxBytes / 1024) }), 'error'); return; }
          if (busy || !o.onPick) return;
          toast(t('picker.importing'));
          run(o.onPick(r.path));
        } }, icon(ic), h('span.picker-name', { text: r.kind === 'up' ? t('picker.up') : r.label }),
        r.kind === 'file' ? h('span.picker-size', { text: fmtSize(r.size || 0) + (r.tooBig ? ' · ' + t('picker.too_big') : '') }) : null);
      if (r.kind === 'file' && pics) b.addEventListener('focus', function () { preview(r.path, r.label + ' · ' + fmtSize(r.size || 0)); });
      list.appendChild(b);
    });
    if (l.entries && !l.entries.length) list.appendChild(h('p.hint', { text: t('picker.empty') }));
    if (l.truncated) list.appendChild(h('p.hint', { text: t('picker.truncated') }));
    focusFirst();
  }
  const dlg = openModal(o.save ? t('picker.title_save') : t('picker.title'), body, [h('button.btn.ghost', { type: 'button', 'data-nav': '', text: t('common.close'), onClick: function () { closeModal(); } })]);
  const card = dlg.querySelector('.modal-card');
  if (card) card.className += ' modal-wide';
  prevImg.style.visibility = 'hidden';
  load('');
}
