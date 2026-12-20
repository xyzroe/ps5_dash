// SPDX-License-Identifier: GPL-3.0-or-later
// Picture picker on the console (docs/M4-NOTES.md): the PS5 browser cannot open <input type=file>, so the server
// lists the console's disks (GET /api/v1/fs) and copies the chosen picture (POST /api/v1/background/import).
// Every row is a real <button> (Cross only produces a native click, no keydown); the focused picture gets a preview
// (one image at a time: full-size JPEGs in a list would be too heavy). Circle/Escape closes the dialog.
import { api } from './api';
import { errText, toast } from './app';
import { closeModal, openModal } from './dialog';
import { clear, h, icon } from './h';
import { focusFirst } from './nav';
import { t } from './i18n';
import { FsList } from './types';

export function fmtSize(n: number): string {
  if (n < 1024) return n + ' B';
  if (n < 1024 * 1024) return Math.round(n / 1024) + ' KB';
  return (Math.round(n / 104857.6) / 10) + ' MB';
}

/** pure: rows of a listing (for tests) */
export function pickerRows(l: FsList, maxBytes: number): { kind: 'up' | 'root' | 'dir' | 'pic'; path: string; label: string; size?: number; tooBig?: boolean }[] {
  const out: { kind: 'up' | 'root' | 'dir' | 'pic'; path: string; label: string; size?: number; tooBig?: boolean }[] = [];
  if (l.roots) { l.roots.forEach(function (r) { out.push({ kind: 'root', path: r.path, label: r.path }); }); return out; }
  const base = l.path === '/' ? '' : (l.path || '');
  out.push({ kind: 'up', path: l.parent || '', label: '..' });
  (l.entries || []).forEach(function (e) {
    if (e.dir) out.push({ kind: 'dir', path: base + '/' + e.name, label: e.name });
    else out.push({ kind: 'pic', path: base + '/' + e.name, label: e.name, size: e.size || 0, tooBig: (e.size || 0) > maxBytes });
  });
  return out;
}

/** importer: background (default) or icon; onPicked gets the whole server answer */
export function pickConsoleFile(maxBytes: number, onPicked: (name: string, res?: any) => void,
  importer?: (path: string) => Promise<{ data: any }>): void {
  const imp = importer || api.importBackground;
  const where = h('p.picker-path');
  const list = h('div.picker-list', { role: 'listbox' });
  const prevImg = h('img.picker-img', { alt: '' }) as HTMLImageElement;
  const prevCap = h('p.hint.picker-cap', { text: t('picker.preview_hint') });
  const body = h('div.picker', null, where, h('div.picker-cols', null, list, h('div.picker-prev', null, prevImg, prevCap)));
  let timer: any = 0, busy = false;

  function preview(path: string, label: string) {
    clearTimeout(timer);
    timer = setTimeout(function () {
      prevImg.src = '/api/v1/fs/file?path=' + encodeURIComponent(path);
      prevImg.style.visibility = 'visible';
      prevCap.textContent = label;
    }, 250);
  }
  function load(path: string) {
    clear(list); where.textContent = path || t('picker.disks');
    list.appendChild(h('p.hint', { text: t('picker.loading') }));
    api.fsList(path).then(function (r) { show(r.data); }, function (e) {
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
      const ic = r.kind === 'up' ? 'back' : r.kind === 'pic' ? 'image' : 'folder';
      const b = h('button.btn.picker-row', { type: 'button', 'data-nav': '', 'data-kind': r.kind, 'data-path': r.path, 'aria-disabled': r.tooBig ? 'true' : null,
        onClick: function () {
          if (r.kind !== 'pic') { load(r.path); return; }
          if (r.tooBig) { toast(t('upload.too_large', { kb: Math.round(maxBytes / 1024) }), 'error'); return; }
          if (busy) return;
          busy = true; toast(t('picker.importing'));
          imp(r.path).then(function (res) { busy = false; closeModal(); onPicked(res.data.name, res.data); },
            function (e) { busy = false; toast(errText(e), 'error'); });
        } }, icon(ic), h('span.picker-name', { text: r.kind === 'up' ? t('picker.up') : r.label }),
        r.kind === 'pic' ? h('span.picker-size', { text: fmtSize(r.size || 0) + (r.tooBig ? ' · ' + t('picker.too_big') : '') }) : null);
      if (r.kind === 'pic') b.addEventListener('focus', function () { preview(r.path, r.label + ' · ' + fmtSize(r.size || 0)); });
      list.appendChild(b);
    });
    if (l.entries && !l.entries.length) list.appendChild(h('p.hint', { text: t('picker.empty') }));
    if (l.truncated) list.appendChild(h('p.hint', { text: t('picker.truncated') }));
    focusFirst();
  }
  const dlg = openModal(t('picker.title'), body, [h('button.btn.ghost', { type: 'button', 'data-nav': '', text: t('common.close'), onClick: function () { closeModal(); } })]);
  const card = dlg.querySelector('.modal-card');
  if (card) card.className += ' modal-wide';
  prevImg.style.visibility = 'hidden';
  load('');
}
