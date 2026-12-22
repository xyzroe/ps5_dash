// SPDX-License-Identifier: GPL-3.0-or-later
// Shared UI context: current state, connection mode, toasts, error text. No framework: modules call app.render().
import { ApiError } from './api';
import { h } from './h';
import { has, t } from './i18n';
import { LiveMode } from './live';
import { State } from './types';

export type Route = 'home' | 'settings' | 'status';

export const app = {
  state: null as State | null,
  mode: 'offline' as LiveMode,
  /** the "Unrecognised" group is open */
  unknownOpen: false,
  route: 'home' as Route,
  refresh: function () { /* set by main */ },
  render: function () { /* set by main */ },
  /** switch the page in place: no history entries (Circle must stay the browser's back / exit) */
  go: function (_r: Route) { /* set by main */ },
  /** reopen the event stream with / without hardware values */
  watchHw: function (_on: boolean) { /* set by main */ },
};

export const isConsole = typeof navigator !== 'undefined' && /PlayStation/i.test(navigator.userAgent || '');

// i18n-dynamic: err.
/** readable text for an API error: translated code + server detail */
export function errText(e: unknown): string {
  if (e instanceof ApiError) {
    const k = 'err.' + e.code;
    const base = has(k) ? t(k) : t('err.generic', { code: e.code });
    return e.detail ? base + ' (' + e.detail + ')' : base;
  }
  return t('err.generic', { code: String(e) });
}

let toastTimer: any = null;
export function toast(msg: string, kind?: 'ok' | 'error'): void {
  let box = document.getElementById('toast');
  if (!box) { box = h('div#toast', { role: 'status', 'aria-live': 'polite' }); document.body.appendChild(box); }
  box.textContent = msg;
  box.className = 'show ' + (kind || 'ok');
  if (toastTimer) clearTimeout(toastTimer);
  toastTimer = setTimeout(function () { box!.className = ''; }, kind === 'error' ? 6000 : 2500);
}
