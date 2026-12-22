// SPDX-License-Identifier: GPL-3.0-or-later
// Tile order and groups. "Move" (tile menu): arrows - keys or the buttons of the bar at the bottom - swap the tile with
// its neighbour, Cross/Enter/Done saves, Circle/Escape puts everything back. Touch and mouse: press and hold a tile,
// then drag it, also into another group. Every change is one PUT layout, so the order stays consistent.
import { api } from './api';
import { app, errText, toast } from './app';
import { h, icon } from './h';
import { Dir } from './nav';
import { t } from './i18n';
import { visibleTiles } from './store';
import { Group, Tile } from './types';

export interface Placement { id: string; order: number; groupId: string | null }

/** pure: move tile `id` by one step in the visible sequence; across a group edge it joins the neighbour's group */
export function stepMove(seq: Placement[], id: string, delta: number): Placement[] {
  const i = seq.findIndex(function (p) { return p.id === id; });
  const j = i + delta;
  if (i < 0 || j < 0 || j >= seq.length) return seq;
  const out = seq.map(function (p) { return { id: p.id, order: p.order, groupId: p.groupId }; });
  const me = out[i], other = out[j];
  if (me.groupId !== other.groupId) { me.groupId = other.groupId; }
  else { out[i] = other; out[j] = me; }
  return renumber(out);
}

export function renumber(seq: Placement[]): Placement[] {
  return seq.map(function (p, k) { return { id: p.id, order: k, groupId: p.groupId }; });
}

/** visible sequence as rendered: ungrouped first, then groups by order, tiles by order */
export function sequence(tiles: Tile[], groups: Group[]): Placement[] {
  const gi: { [id: string]: number } = {};
  groups.slice().sort(function (a, b) { return a.order - b.order; }).forEach(function (g, k) { gi[g.id] = k + 1; });
  return tiles.slice().sort(function (a, b) {
    const ga = a.groupId && gi[a.groupId] ? gi[a.groupId] : 0, gb = b.groupId && gi[b.groupId] ? gi[b.groupId] : 0;
    return ga - gb || a.order - b.order || (a.id < b.id ? -1 : 1);
  }).map(function (x) { return { id: x.id, order: x.order, groupId: x.groupId && gi[x.groupId] ? x.groupId : null }; });
}

/** orders/groups of the given tiles and, optionally, the group list in one request */
export function saveLayout(places: Placement[] | null, groups?: Group[]): Promise<void> {
  return api.putLayout({ tiles: places || undefined, groups: groups })
    .then(function () { app.refresh(); }, function (e) { toast(errText(e), 'error'); app.refresh(); throw e; });
}

/* ---- move mode (D-pad) ---- */
export const moving = { id: '' as string };
let before: { [id: string]: Placement } = {};   // places to go back to on Circle

function columns(): number {
  const tiles = document.querySelectorAll('.grid [data-tile]');
  if (tiles.length < 2) return 1;
  const top = (tiles[0] as HTMLElement).getBoundingClientRect().top;
  let n = 0;
  for (let i = 0; i < tiles.length; i++) if (Math.abs((tiles[i] as HTMLElement).getBoundingClientRect().top - top) < 4) n++;
  return Math.max(1, n);
}

export function startMove(id: string): void {
  if (!app.state) return;
  before = {};
  app.state.tiles.forEach(function (x) { before[x.id] = { id: x.id, order: x.order, groupId: x.groupId }; });
  moving.id = id;
  app.render(); focusTile(id);
}

/** bar at the bottom while a tile is moved (pointer and touch use its buttons, the D-pad does not need them) */
export function moveBar(): HTMLElement | null {
  if (!moving.id) return null;
  const b = function (dir: Dir | 'ok' | 'back', label: string, ic: string, cls: string, text?: string) {
    return h('button.btn' + cls, { type: 'button', 'data-move': dir, 'aria-label': label, title: label, onClick: function () { moveKey(dir); } },
      icon(ic), text ? h('span', { text: text }) : null);
  };
  return h('div.move-bar', { 'data-move-bar': '', role: 'toolbar' }, h('span.move-hint', { text: t('order.move_hint') }),
    b('left', t('order.left'), 'back', ''), b('right', t('order.right'), 'next', ''),
    b('back', t('common.cancel'), 'close', '', t('common.cancel')), b('ok', t('common.done'), 'check', '.primary', t('common.done')));
}

/** tiles that can be moved: what the page shows (unrecognised services have no place) */
function movable(): Tile[] { return app.state ? visibleTiles(app.state) : []; }

function setPlaces(by: { [id: string]: Placement }): void {
  app.state!.tiles.forEach(function (tl) { const p = by[tl.id]; if (p) { tl.order = p.order; tl.groupId = p.groupId; } });
}

function focusTile(id: string): void {
  const el = document.querySelector('[data-tile="' + id.replace(/"/g, '') + '"]') as HTMLElement | null;
  if (el) el.focus();
}

/** returns true if the key was consumed by move mode */
export function moveKey(dir: Dir | 'ok' | 'back'): boolean {
  if (!moving.id || !app.state) return false;
  if (dir === 'ok' || dir === 'back') {
    const was = moving.id;
    moving.id = '';
    if (dir === 'back') setPlaces(before);
    else saveLayout(renumber(sequence(movable(), app.state.groups))).catch(function () { /* toast shown */ });
    app.render(); focusTile(was);
    return true;
  }
  const delta = dir === 'left' ? -1 : dir === 'right' ? 1 : (dir === 'up' ? -1 : 1) * columns();
  let seq = sequence(movable(), app.state.groups);
  const steps = Math.abs(delta), one = delta < 0 ? -1 : 1;
  for (let k = 0; k < steps; k++) seq = stepMove(seq, moving.id, one);
  const by: { [id: string]: Placement } = {};
  seq.forEach(function (p) { by[p.id] = p; });
  setPlaces(by);
  const id = moving.id;
  app.render();
  focusTile(id);
  return true;
}

/* ---- drag (touch + mouse): press and hold ---- */
const HOLD_MS = 450;
export function installDrag(root: HTMLElement): void {
  let timer: any = null, drag: HTMLElement | null = null, startX = 0, startY = 0, dropped = 0;
  function wrapOf(el: Element | null): HTMLElement | null {
    while (el && el !== root) { if ((el as HTMLElement).hasAttribute && (el as HTMLElement).hasAttribute('data-wrap')) return el as HTMLElement; el = el.parentNode as Element; }
    return null;
  }
  function pt(e: any): { x: number; y: number } { const s = e.touches && e.touches[0] ? e.touches[0] : e; return { x: s.clientX, y: s.clientY }; }
  function down(e: any) {
    if (moving.id || (e.type === 'mousedown' && e.button)) return;
    const w = wrapOf(e.target);
    if (!w || !w.parentNode || !(w.parentNode as HTMLElement).hasAttribute('data-group-grid')) return;
    const p = pt(e); startX = p.x; startY = p.y;
    timer = setTimeout(function () { drag = w; w.className += ' dragging'; document.documentElement.className += ' is-dragging'; }, HOLD_MS);
  }
  function move(e: any) {
    const p = pt(e);
    if (!drag) { if (timer && (Math.abs(p.x - startX) > 8 || Math.abs(p.y - startY) > 8)) { clearTimeout(timer); timer = null; } return; }
    if (e.cancelable) e.preventDefault();
    const under = document.elementFromPoint(p.x, p.y);
    const target = wrapOf(under);
    if (target && target !== drag && target.parentNode) {
      const r = target.getBoundingClientRect();
      const after = p.x > r.left + r.width / 2;
      target.parentNode.insertBefore(drag, after ? target.nextSibling : target);
    } else if (under) {
      let g: any = under;   // empty area of a group's grid
      while (g && g !== root && !(g.hasAttribute && g.hasAttribute('data-group-grid'))) g = g.parentNode;
      if (g && g !== root && g !== drag.parentNode) g.appendChild(drag);
    }
  }
  function up() {
    if (timer) { clearTimeout(timer); timer = null; }
    if (!drag) return;
    drag.className = drag.className.replace(/\s*dragging/g, '');
    document.documentElement.className = document.documentElement.className.replace(/\s*is-dragging/g, '');
    drag = null; dropped = Date.now();
    const seq: Placement[] = [];
    const grids = root.querySelectorAll('[data-group-grid]');
    for (let g = 0; g < grids.length; g++) {
      const gid = grids[g].getAttribute('data-group-grid') || null;
      const ws = grids[g].querySelectorAll('[data-wrap]');
      for (let k = 0; k < ws.length; k++) seq.push({ id: ws[k].getAttribute('data-wrap')!, order: 0, groupId: gid });
    }
    saveLayout(renumber(seq)).catch(function () { /* toast shown */ });
  }
  // the click that ends a drag must not open the tile
  root.addEventListener('click', function (e) { if (Date.now() - dropped < 400) { e.preventDefault(); e.stopPropagation(); } }, true);
  root.addEventListener('touchstart', down, { passive: true } as any);
  root.addEventListener('touchmove', move, { passive: false } as any);
  root.addEventListener('touchend', up);
  root.addEventListener('touchcancel', up);
  root.addEventListener('mousedown', down);
  document.addEventListener('mousemove', move);
  document.addEventListener('mouseup', up);
}
