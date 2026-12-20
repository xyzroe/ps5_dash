// SPDX-License-Identifier: GPL-3.0-or-later
// Boot: first render from one GET state, then live updates (SSE, fallback polling). Hash routes: #/ and #/settings.
import './style.css';
import { api } from './api';
import { app, errText } from './app';
import { closeModal, modalOpen, tileMenu } from './dialog';
import { resolveLang, setLang, t } from './i18n';
import { focusFirst, installNav } from './nav';
import { onScan } from './discovery';
import { startLive } from './live';
import { applyPatch } from './store';
import { State } from './types';
import { openTile, renderApp, setLiveMode, updateTiles } from './views';

const root = document.getElementById('app')!;

function applySettings(s: State): void {
  setLang(resolveLang(s.settings.lang));
  const html = document.documentElement;
  let theme = s.settings.theme;
  if (theme === 'auto') theme = window.matchMedia && window.matchMedia('(prefers-color-scheme: light)').matches ? 'light' : 'dark';
  html.setAttribute('data-theme', theme);
  html.style.setProperty('--accent', s.settings.accent);
}

function setState(s: State): void {
  const first = !app.state;
  const prevLang = app.state ? app.state.settings.lang : '';
  app.state = s;
  applySettings(s);
  if (!modalOpen() || prevLang !== s.settings.lang) render();
  if (first) focusFirst();
}

function render(): void { renderApp(root); document.title = 'ps5-dash'; }

function route(): void {
  app.route = location.hash === '#/settings' ? 'settings' : 'home';
  render();
  focusFirst();
}

app.render = render;

if (/PlayStation/i.test(navigator.userAgent || '')) document.documentElement.className += ' ps5-console';
setLang(resolveLang('auto'));
render();

installNav({
  back: function () {
    if (closeModal()) return;
    if (app.editMode) { app.editMode = false; render(); return; }
    if (app.route === 'settings') location.hash = '#/';
  },
  menu: function (el) {
    const id = el.getAttribute('data-tile');
    const tile = app.state && app.state.tiles.filter(function (x) { return x.id === id; })[0];
    if (tile) tileMenu(tile, function () { openTile(tile); });
  },
});
window.addEventListener('hashchange', route);

api.state().then(function (r) {
  app.route = location.hash === '#/settings' ? 'settings' : 'home';
  setState(r.data);
  const live = startLive({
    full: setState,
    patch: function (p) { if (!app.state) return; app.state = applyPatch(app.state, p); updateTiles(p.tiles); },
    mode: function (m) { app.mode = m; setLiveMode(m); },
    etag: function () { return app.state ? app.state.etag : ''; },
    scan: onScan,
  });
  app.refresh = live.refresh;
}, function (e) {
  root.appendChild(document.createTextNode(t('home.load_failed') + ': ' + errText(e)));
  setTimeout(function () { location.reload(); }, 5000);
});
