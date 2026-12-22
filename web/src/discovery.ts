// SPDX-License-Identifier: GPL-3.0-or-later
// Search for services: header button + progress (SSE "scan"), full scan from the settings; links through the console
// interface address.
import { api } from './api';
import { app, errText, toast } from './app';
import { confirmDialog } from './dialog';
import { h, icon } from './h';
import { t } from './i18n';
import { linkHost } from './store';
import { ScanStatus } from './types';

export function pageLinkHost(): string {
  const ip = app.state ? app.state.server.host_ip : undefined;
  return linkHost(location.hostname, app.state && app.state.server.network === false ? undefined : ip);
}

export function scanLabel(s: ScanStatus | undefined): string {
  if (s && s.status === 'running') {
    const pct = s.total ? Math.floor(((s.done || 0) * 100) / s.total) : 0;
    return s.mode === 'full' ? t('scan.full_progress', { pct: pct, found: s.found || 0 }) : t('scan.running');
  }
  return t('scan.button');
}

export function scanButton(): HTMLElement {
  const s = app.state ? app.state.scan : undefined;
  return h('button.btn.icon-btn', {
    type: 'button', 'data-nav': '', id: 'btn-scan', title: t('scan.title'),
    'aria-busy': String(!!s && s.status === 'running'),
    onClick: function () { startScan('quick'); },
  }, icon('search'), h('span.lbl', { text: scanLabel(s) }));
}

export function startScan(mode: 'quick' | 'full'): void {
  api.scan(mode).then(function (r) {
    if (!r.data) return;
    if (!r.data.started) toast(t('scan.busy'));
    onScan(r.data.scan);
  }, function (e) { toast(errText(e), 'error'); });
}

let lastStatus = '';
/** SSE "scan" event / POST scan reply */
export function onScan(s: ScanStatus): void {
  if (!app.state) return;
  app.state.scan = s;
  const b = document.getElementById('btn-scan');
  if (b) {
    b.setAttribute('aria-busy', String(s.status === 'running'));
    const l = b.querySelector('.lbl');
    if (l) l.textContent = scanLabel(s);
  }
  const p = document.getElementById('scan-full-state');
  if (p) p.textContent = s.status === 'running' ? scanLabel(s) : t('scan.full_hint');
  if (lastStatus === 'running' && s.status === 'idle' && s.new && s.mode === 'full') toast(t('scan.found_new', { n: s.new }));
  lastStatus = s.status;
}

/** settings: look at every port of the console (asks first) */
export function fullScanButton(): HTMLElement {
  return h('button.btn', { type: 'button', 'data-nav': '', id: 'btn-scan-full', onClick: function () {
    confirmDialog(t('scan.full_q'), t('scan.full'), function () { startScan('full'); });
  } }, h('span', { text: t('scan.full') }));
}
