// SPDX-License-Identifier: GPL-3.0-or-later
// Spatial navigation for the D-pad / gamepad / keyboard (docs/archive/PLAN.md §5.3): Arrow* moves focus to the nearest
// focusable element in that direction (projection distance + lateral deviation), Enter = activate, Escape = back,
// F2 / "m" = tile menu, F5/F6 (L1/R1) = previous/next group; key map in keys.ts (probe S4, 12.60).
// Cross sends no key on the PS5, only a native click: move mode takes that click as "ok". Elements take part with the attribute data-nav;
// an open dialog ([data-nav-scope]) traps the focus. Gamepad API is polled only if present (feature-detect).
import { isDir, keyAction } from './keys';
export type Dir = 'left' | 'right' | 'up' | 'down';
export interface Rect { left: number; top: number; width: number; height: number }

/** index of the best candidate from `from` in direction `dir`, or -1. Pure: tested with plain rectangles. */
export function pickNext(from: Rect, cands: Rect[], dir: Dir): number {
  const fx = from.left + from.width / 2, fy = from.top + from.height / 2;
  let best = -1, bestScore = Infinity;
  for (let i = 0; i < cands.length; i++) {
    const c = cands[i];
    const cx = c.left + c.width / 2, cy = c.top + c.height / 2;
    let main: number, lat: number;
    if (dir === 'left') { main = from.left - (c.left + c.width); lat = Math.abs(cy - fy); if (cx >= fx - 1) continue; }
    else if (dir === 'right') { main = c.left - (from.left + from.width); lat = Math.abs(cy - fy); if (cx <= fx + 1) continue; }
    else if (dir === 'up') { main = from.top - (c.top + c.height); lat = Math.abs(cx - fx); if (cy >= fy - 1) continue; }
    else { main = c.top - (from.top + from.height); lat = Math.abs(cx - fx); if (cy <= fy + 1) continue; }
    if (main < 0) main = 0;
    // overlapping in the cross axis = same row/column: strongly preferred
    const overlap = dir === 'left' || dir === 'right'
      ? Math.min(from.top + from.height, c.top + c.height) - Math.max(from.top, c.top)
      : Math.min(from.left + from.width, c.left + c.width) - Math.max(from.left, c.left);
    const score = main + lat * (overlap > 0 ? 0.5 : 2) + (overlap > 0 ? 0 : 1000);
    if (score < bestScore) { bestScore = score; best = i; }
  }
  return best;
}

let sawKeys = false;   // the browser already maps the D-pad to arrow keys: then the Gamepad API is ignored

function visible(el: HTMLElement): boolean {
  if ((el as any).disabled) return false;
  const r = el.getBoundingClientRect();
  return !!(r.width || r.height || el.getClientRects().length);
}

export function scopeRoot(): ParentNode {
  const scopes = document.querySelectorAll('[data-nav-scope]');
  return scopes.length ? scopes[scopes.length - 1] : document;
}

export function focusables(): HTMLElement[] {
  const list = scopeRoot().querySelectorAll('[data-nav]');
  const out: HTMLElement[] = [];
  for (let i = 0; i < list.length; i++) if (visible(list[i] as HTMLElement)) out.push(list[i] as HTMLElement);
  return out;
}

export function move(dir: Dir): boolean {
  const items = focusables();
  if (!items.length) return false;
  const cur = document.activeElement as HTMLElement | null;
  const idx = cur ? items.indexOf(cur) : -1;
  if (idx < 0) { focusEl(items[0]); return true; }
  const others = items.filter(function (_, i) { return i !== idx; });
  const n = pickNext(cur!.getBoundingClientRect(), others.map(function (e) { return e.getBoundingClientRect(); }), dir);
  if (n < 0) return false;
  focusEl(others[n]);
  return true;
}

export function focusEl(el: HTMLElement | null): void {
  if (!el) return;
  el.focus();
  if ((el as any).scrollIntoView) { try { el.scrollIntoView({ block: 'nearest', inline: 'nearest' } as any); } catch (e) { el.scrollIntoView(false); } }
}

/** the first tile of the home page, else the first control */
export function focusFirst(): void {
  const f = focusables();
  if (f.length) focusEl(f.filter(function (e) { return e.hasAttribute('data-tile'); })[0] || f[0]);
}

export interface NavHandlers {
  /** Escape / Circle: close the top overlay; false = nothing to close, the browser keeps the key (history back / exit) */
  back(): boolean; menu(el: HTMLElement): void;
  /** modes that take the D-pad over (tile move mode): return true if consumed */
  intercept?(k: Dir | 'ok' | 'back'): boolean;
}

function isTextInput(el: Element | null): boolean {
  if (!el) return false;
  const tag = el.tagName;
  if (tag === 'TEXTAREA') return true;
  if (tag !== 'INPUT') return false;
  const type = (el as HTMLInputElement).type;
  return type === 'text' || type === 'number' || type === 'url' || type === 'search';
}

/** L1/R1: focus the first element of the previous/next tile group (section.group), wrapping */
export function jumpGroup(step: number): boolean {
  const groups = Array.prototype.slice.call(scopeRoot().querySelectorAll('section.group, section.tiles')) as HTMLElement[];
  if (groups.length < 2) return false;
  const cur = document.activeElement as HTMLElement | null;
  let idx = -1;
  for (let i = 0; i < groups.length; i++) if (cur && groups[i].contains(cur)) idx = i;
  for (let k = 1; k <= groups.length; k++) {
    const g = groups[((idx < 0 ? (step > 0 ? -1 : 0) : idx) + step * k + groups.length * k) % groups.length];
    const f = g.querySelector('[data-nav]') as HTMLElement | null;
    if (f && visible(f)) { focusEl(f); return true; }
  }
  return false;
}

/** Input mode: "pad" after a D-pad / key action, "pointer" after a real pointer movement. In pad mode the PS5
 *  browser's Cross is a native click at the (hidden) cursor position, which can sit over any element: such a click
 *  is redirected to the element we focused. Native clicks have detail >= 1; element.click() and keyboard
 *  activation have detail 0 and are never redirected (so our own redirect cannot fire twice). */
let inputMode: 'pad' | 'pointer' = 'pointer';
let lastPt: { x: number; y: number } | null = null;
const POINTER_THRESHOLD = 6;
export function setInputMode(m: 'pad' | 'pointer'): void { inputMode = m; lastPt = null; }

/** the click target is inside (or a label of) the focused element: the click is "ours" anyway */
function onFocused(target: EventTarget | null, f: HTMLElement): boolean {
  const t = target as Node | null;
  if (!t) return false;
  if (f === t || f.contains(t)) return true;
  const lab = (t as Element).closest ? (t as Element).closest('label') as HTMLLabelElement | null : null;
  return !!(lab && (lab.control === f || lab.contains(f)));
}

function padFocus(): HTMLElement | null {
  const f = document.activeElement as HTMLElement | null;
  return f && f !== document.body && f !== document.documentElement ? f : null;
}

export function installNav(handlers: NavHandlers): void {
  document.addEventListener('keydown', function (e: KeyboardEvent) {
    const act = keyAction(e);
    if (act) setInputMode('pad');
    const dir = isDir(act) ? act : null;
    const active = document.activeElement;
    const text = isTextInput(active);
    const ik: Dir | 'ok' | 'back' | null = dir || (act === 'ok' ? 'ok' : act === 'back' ? 'back' : null);
    if (ik && handlers.intercept && !text && handlers.intercept(ik)) { e.preventDefault(); return; }
    if (dir) {
      sawKeys = true;
      // inside a text field left/right edit the text; up/down still navigate
      if (text && (dir === 'left' || dir === 'right')) return;
      if (move(dir)) e.preventDefault();
      return;
    }
    // only when something was closed: otherwise the browser goes back / closes itself as in every other PS5 app
    if (act === 'back') { if (handlers.back()) e.preventDefault(); return; }
    if ((act === 'menu' || (e.key === 'm' && !text)) && active && (active as HTMLElement).hasAttribute('data-tile')) {
      e.preventDefault(); handlers.menu(active as HTMLElement); return;
    }
    if ((act === 'prev' || act === 'next') && !text) { if (jumpGroup(act === 'next' ? 1 : -1)) e.preventDefault(); }
  });
  document.addEventListener('mousemove', function (e: MouseEvent) {
    // synthetic mousemoves after scrolling repeat the same coordinates: only a real movement switches the mode
    const p = { x: e.screenX || e.clientX, y: e.screenY || e.clientY };
    if (!lastPt) { lastPt = p; return; }
    if (Math.abs(p.x - lastPt.x) + Math.abs(p.y - lastPt.y) >= POINTER_THRESHOLD) inputMode = 'pointer';
    lastPt = p;
  }, true);
  document.addEventListener('touchstart', function () { inputMode = 'pointer'; }, true);
  // pad mode: a native press elsewhere must not move the focus away from our element
  function guardPress(e: MouseEvent) {
    if (inputMode !== 'pad' || !(e.detail >= 1)) return;
    const f = padFocus();
    if (f && !onFocused(e.target, f) && e.cancelable) e.preventDefault();
  }
  document.addEventListener('mousedown', guardPress, true);
  document.addEventListener('click', function (e: MouseEvent) {
    // Cross on the PS5 = a click with no key event: a mode that owns "ok" (tile move) gets it first
    // (its own buttons work for a real pointer; in pad mode the hidden cursor may sit on them)
    const bar = inputMode === 'pointer' && (e.target as Element).closest && (e.target as Element).closest('[data-move-bar]');
    if (!bar && handlers.intercept && handlers.intercept('ok')) { e.preventDefault(); e.stopImmediatePropagation(); return; }
    if (inputMode !== 'pad' || !(e.detail >= 1)) return;
    const f = padFocus();
    if (!f || onFocused(e.target, f)) return;
    e.preventDefault(); e.stopImmediatePropagation();
    f.click();
  }, true);
  pollGamepad(handlers);
}

// Gamepad API (if the browser has it): D-pad 12-15, cross 0 = Enter, circle 1 = back, square 2 = menu
function pollGamepad(handlers: NavHandlers): void {
  const nav: any = navigator;
  if (!nav.getGamepads || typeof requestAnimationFrame === 'undefined') return;
  const prev: { [k: number]: boolean } = {};
  const map: { [b: number]: string } = { 12: 'up', 13: 'down', 14: 'left', 15: 'right', 0: 'ok', 1: 'back', 2: 'menu' };
  function tick() {
    if (sawKeys) return;
    const pads = nav.getGamepads() || [];
    for (let p = 0; p < pads.length; p++) {
      const g = pads[p];
      if (!g) continue;
      for (const b in map) {
        const bi = +b, down = !!(g.buttons[bi] && g.buttons[bi].pressed);
        if (down && !prev[bi]) {
          const a = map[bi], act = document.activeElement as HTMLElement | null;
          if ((a === 'ok' || a === 'back' || a === 'up' || a === 'down' || a === 'left' || a === 'right') && handlers.intercept && handlers.intercept(a as Dir | 'ok' | 'back')) { /* consumed */ }
          else if (a === 'ok') { if (act) act.click(); }
          else if (a === 'back') handlers.back();
          else if (a === 'menu') { if (act && act.hasAttribute('data-tile')) handlers.menu(act); }
          else move(a as Dir);
        }
        prev[bi] = down;
      }
    }
    requestAnimationFrame(tick);
  }
  requestAnimationFrame(tick);
}
