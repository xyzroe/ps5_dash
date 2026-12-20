// SPDX-License-Identifier: GPL-3.0-or-later
// M2 UI: scan button + progress (SSE "scan"), found tiles (new badge, "Unknown service :port", pin), links through
// the console interface address, settings card (show unknown, full scan, home-screen shortcut).
import { api } from './api';
import { app, errText, toast } from './app';
import { confirmDialog } from './dialog';
import { h, icon } from './h';
import { pickName, t } from './i18n';
import { linkHost } from './store';
import { ScanStatus, Tile } from './types';

// i18n-dynamic: shortcut.state.

export function pageLinkHost(): string {
  const ip = app.state ? app.state.server.host_ip : undefined;
  return linkHost(location.hostname, app.state && app.state.server.network === false ? undefined : ip);
}

export function tileName(tile: Tile): string {
  if (!tile.name && tile.discovery && tile.discovery.unknown) return t('disc.unknown', { port: tile.discovery.port });
  return pickName(tile.name, tile.id);
}

export function isFound(tile: Tile): boolean { return !!tile.discovery; }

export function newBadge(tile: Tile): HTMLElement | null {
  return tile.discovery && tile.discovery.new ? h('span.badge-new', { text: t('disc.new') }) : null;
}

export function pinTile(tile: Tile): void {
  api.pin(tile.id).then(function () { toast(t('disc.pinned', { name: tileName(tile) })); app.refresh(); },
    function (e) { toast(errText(e), 'error'); });
}

function scanLabel(s: ScanStatus | undefined): string {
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
  if (p) p.textContent = scanLabel(s);
  if (lastStatus === 'running' && s.status === 'idle' && s.new) toast(t('scan.found_new', { n: s.new }));
  lastStatus = s.status;
}

/** settings card: show unknown services, full scan (with confirmation), home-screen shortcut */
export function discoverySettings(row: (label: string, ctl: HTMLElement) => HTMLElement,
                                  toggle: (name: string, on: boolean, cb: (v: boolean) => void) => HTMLElement,
                                  save: (part: { show_unknown: boolean }) => void): HTMLElement {
  const s = app.state!;
  const sc = s.shortcut;
  const st = s.scan;
  const fullBtn = h('button.btn', { type: 'button', 'data-nav': '', id: 'btn-scan-full', onClick: function () {
    confirmDialog(t('scan.full_q'), t('scan.full'), function () { startScan('full'); });
  } }, h('span', { text: t('scan.full') }));
  const reBtn = h('button.btn', { type: 'button', 'data-nav': '', id: 'btn-shortcut', onClick: function () {
    api.shortcut('reinstall').then(function () { toast(t('shortcut.requested')); setTimeout(app.refresh, 1500); },
      function (e) { toast(errText(e), 'error'); });
  } }, h('span', { text: t('shortcut.reinstall') }));
  const scText = sc ? t('shortcut.state.' + sc.state) + (sc.deeplink ? ' — ' + sc.deeplink : '') + (sc.error ? ' (' + sc.error + ')' : '') : '';
  return h('section.card', { id: 'card-discovery' }, h('h2', { text: t('disc.title') }),
    row(t('disc.show_unknown'), toggle('unknown', s.settings.show_unknown, function (v) { save({ show_unknown: v }); })),
    row(t('scan.full_label'), h('span.set-inline', null, fullBtn, h('span#scan-full-state.muted', { text: scanLabel(st) }))),
    row(t('disc.address'), h('span', { text: s.server.network === false ? t('disc.no_network') : (s.server.host_ip || '') })),
    row(t('shortcut.label'), h('span.set-inline', null, reBtn, h('span#shortcut-state.muted', { text: scText }))));
}
