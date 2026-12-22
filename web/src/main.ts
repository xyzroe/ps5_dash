// SPDX-License-Identifier: GPL-3.0-or-later
// Boot: first render from one GET state, then live updates (SSE, fallback polling). Pages home/settings live in memory (no history
// entries, so Circle stays the browser's back/exit); #/settings in the URL is only read as a deep link.
import './style.css';
import { api } from './api';
import { app, errText, Route } from './app';
import { closeModal, modalOpen, tileMenu } from './dialog';
import { resolveLang, setLang, t } from './i18n';
import { focusFirst, installNav } from './nav';
import { onScan } from './discovery';
import { startLive } from './live';
import { applyPatch } from './store';
import { State } from './types';
import { applyAppearance } from './theme';
import { onHw, syncStatus } from './status';
import { installDrag, moveKey } from './order';
import { onTask, tasks } from './pm';
import { openTile, renderApp, setLiveMode, updateTiles } from './views';

const root = document.getElementById('app')!;

function applySettings(s: State): void {
  setLang(resolveLang(s.settings.lang));
  applyAppearance(s.settings, s.media ? s.media.patterns : null);
  // tasks still running on the server (after a reload): keep their progress labels
  const run = s.pldmgr && s.pldmgr.tasks ? s.pldmgr.tasks : [];
  for (const id in tasks) if (!run.some(function (x) { return x.tile === id; })) delete tasks[id];
  run.forEach(function (x) { if (!tasks[x.tile]) tasks[x.tile] = { action: x.action, elapsed: 0 }; });
}

function setState(s: State): void {
  const first = !app.state;
  const prevLang = app.state ? app.state.settings.lang : '';
  app.state = s;
  applySettings(s);
  if (!modalOpen() || prevLang !== s.settings.lang) render();
  if (first) focusFirst();
}

function render(): void {
  if (app.route === 'status' && app.state && app.state.settings.hw_enabled === false) app.route = 'home';
  renderApp(root); document.title = 'ps5-dash';
  syncStatus();
}
function hashRoute(): Route { return location.hash === '#/settings' ? 'settings' : location.hash === '#/status' ? 'status' : 'home'; }

function route(): void {
  app.route = hashRoute();
  render();
  focusFirst();
}

function go(r: Route): void {
  app.route = r;
  // drop a deep-link hash in place (replaceState adds no history entry)
  if (location.hash && history.replaceState) history.replaceState(null, '', location.pathname + location.search);
  render();
  focusFirst();
}

app.render = render;
app.go = go;

if (/PlayStation/i.test(navigator.userAgent || '')) document.documentElement.className += ' ps5-console';
setLang(resolveLang('auto'));
render();

installDrag(root);
installNav({
  intercept: function (k) { return !modalOpen() && moveKey(k); },
  back: function () {
    if (closeModal()) return true;
    if (app.editMode) { app.editMode = false; render(); return true; }
    if (app.route !== 'home') { go('home'); return true; }
    return false;
  },
  menu: function (el) {
    const id = el.getAttribute('data-tile');
    const tile = app.state && app.state.tiles.filter(function (x) { return x.id === id; })[0];
    if (tile) tileMenu(tile, function () { openTile(tile); });
  },
});
window.addEventListener('hashchange', route);
document.addEventListener('visibilitychange', syncStatus);

api.state().then(function (r) {
  app.route = hashRoute();
  setState(r.data);
  const live = startLive({
    full: setState,
    patch: function (p) { if (!app.state) return; app.state = applyPatch(app.state, p); updateTiles(p.tiles); },
    mode: function (m) { app.mode = m; setLiveMode(m); },
    etag: function () { return app.state ? app.state.etag : ''; },
    scan: onScan,
    hw: onHw,
    task: function (ev) {
      onTask(ev, function (id) {
        const tl = app.state && app.state.tiles.filter(function (x) { return x.id === id; })[0];
        if (tl) updateTiles([tl]);
      });
    },
  });
  app.refresh = live.refresh;
  app.watchHw = live.watchHw;
  if (app.route === 'status') live.watchHw(!document.hidden);   // opened with #/status
}, function (e) {
  root.appendChild(document.createTextNode(t('home.load_failed') + ': ' + errText(e)));
  setTimeout(function () { location.reload(); }, 5000);
});
