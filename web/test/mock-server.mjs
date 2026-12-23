// SPDX-License-Identifier: GPL-3.0-or-later
// Node mock of the ps5-dash REST/SSE API (docs/API.md) for UI development without a console and for tests.
//   node web/test/mock-server.mjs [--port 3000] [--scenario normal|flaky|empty]   serves web/dist + /api/v1
// Scenarios: demo (everything for screenshots), pm (Payload Manager tiles: launch with SSE task progress, stop, PM icon + catalog), pmoff (API off),
// normal (3 tiles, one goes offline/online every 10 s), flaky (SSE refused: UI must fall back to
// polling), empty (no tiles). Mutations require X-PS5Dash-Request: 1 or same Origin, like the real server.
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';

const here = path.dirname(new URL(import.meta.url).pathname);

export function makeState(scenario = 'normal') {
  const tile = (id, name, port, state) => ({
    id, name, icon: null, url: `http://{host}:${port}/`, state, lastStatus: null,
    kind: 'manual', edited: false, signatureId: null, check: { type: 'http', port, path: '/', expect: [] }, hidden: false,
    order: 0, groupId: null, actions: { open: true, launch: false, stop: false, hide: false, delete: true }, pm_id: null, pm: null, pm_icon: null,
  });
  const tiles = scenario === 'empty' ? [] : [
    tile('man:u1', { en: 'Payload Manager', ru: 'Payload Manager' }, 8084, 'online'),
    tile('man:u2', { en: 'Transmission' }, 9091, 'online'),
    tile('man:u3', { en: 'FTP server', ru: 'FTP server (ru)' }, 2121, 'offline'),
  ];
  if (scenario === 'discovery' || scenario === 'merged') {
    const d = (id, name, port, extra) => ({ ...tile(id, name, port, 'online'), kind: name ? 'service' : 'unknown', order: 1000 + port,
      actions: { open: true, launch: false, stop: false, hide: true, delete: false },
      discovery: { port, kind: 'http', inactive: false, present: true, title: null, ...extra } });
    tiles.push(d('unk:8123', null, 8123, {}));
    tiles.push(d('sig:ftpsrv', { en: 'ftpsrv' }, 2122, {}));
    tiles.push(d('sig:old', { en: 'Old one' }, 7000, { inactive: true, present: false }));
  }
  if (scenario === 'pm' || scenario === 'pmoff' || scenario === 'merged') {
    const on = scenario !== 'pmoff';
    const pm = (id) => ({ id, known: true, installed: true, error: null, task: null, slots: [{ slot: `repo/${id}@1a2b3c4d`, kind: 'repo' }] });
    tiles[2].pm_id = 'ftpsrv'; tiles[2].pm = pm('ftpsrv'); tiles[2].actions.launch = on; tiles[2].icon = 'glyph:folder';
    tiles[1].pm_id = 'transmission-ps5'; tiles[1].pm = pm('transmission-ps5'); tiles[1].signatureId = 'transmission'; tiles[1].id = 'sig:transmission'; tiles[1].kind = 'service';
    tiles[1].actions = { open: true, launch: false, stop: on, hide: true, delete: false }; tiles[1].pm_icon = '/icon/pm/k1.png';
  }
  if (scenario === 'demo') {
    tiles.length = 0;
    const add = (id, name, port, state, o = {}) => { const man = id.startsWith('man:'); const t = { ...tile(id, name, port, state), kind: man ? 'manual' : name ? 'service' : 'unknown', ...o,
      actions: { open: true, launch: state === 'offline', stop: false, hide: !man, delete: man, ...(o.actions || {}) }, order: tiles.length }; t.discovery = { port, kind: 'http', inactive: false, present: true, title: null }; tiles.push(t); };
    add('sig:pldmgr', { en: 'Payload Manager' }, 8084, 'online'); add('sig:transmission', { en: 'Transmission' }, 9091, 'online', { actions: { stop: true }, pm_icon: '/icon/pm/k1.png' });
    add('sig:ftpsrv', { en: 'FTP server', ru: 'FTP server (ru)' }, 2121, 'offline'); add('sig:wfm', { en: 'PS5 Web File Manager with a long name' }, 8080, 'online', { actions: { stop: true } });
    add('sig:hsm', { en: 'Home Screen Manager' }, 8888, 'offline', { pm_icon: '/icon/pm/k1.png' }); add('sig:elfldr', { en: 'elfldr' }, 9021, 'online');
    add('sig:garlic', { en: 'Garlic SaveMgr' }, 8082, 'online', { actions: { stop: true } }); add('man:u1', { en: 'NAS', ru: 'Storage (ru)' }, 5000, 'online', { groupId: 'g1' });
    add('sig:jelly', { en: 'Jellyfin' }, 8096, 'checking', { groupId: 'g1' });
    add('unk:9050', null, 9050, 'online'); add('unk:8123', null, 8123, 'online');
    add('sig:klog', { en: 'klogsrv' }, 3232, 'online', { hidden: true }); add('unk:7000', null, 7000, 'online', { hidden: true });
  }
  tiles.forEach((t, i) => { if (!t.discovery) t.order = i; });
  return {
    etag: 'W/"s1-c1"', config_rev: 1,
    server: { app: 'ps5-dash', version: 'mock', platform: 'host', port: 10000, base_port: 10000, fallback_port: false, took_over: false, uptime: 1, dev_mode: false, config_readonly: false, signatures: 73, host_ip: '192.168.1.50', network: true, repo: 'https://github.com/xyzroe/ps5_dash' },
    settings: { port: 10000, lang: 'auto', theme: 'dark', accent: '#4f8cff', tile_size: 'm', background: { kind: 'color', value: '', fit: 'cover', dim: 0.4, scale: 100 }, header_color: 'auto', icon_source: 'pm', health_interval_s: 5, scan_interval_s: 60, show_offline: true, hw_enabled: true, scan: { extra_ports: [], exclude_ports: [] } },
    groups: scenario === 'demo' ? [{ id: 'g1', name: { en: 'Media', ru: 'Media (ru)' }, order: 0, collapsed: false }] : [], tiles, scan: { available: true, status: 'idle', mode: null, done: 0, total: 0, found: 0, new: 0 }, shortcut: { titleId: 'DASH10000', state: 'installed', present: true, port: 10000, ip: '192.168.1.50', deeplink: 'http://192.168.1.50:10000/', error: null, hung: false, at: 1 },
    pldmgr: ['pm', 'merged', 'demo'].includes(scenario) ? { checked: true, available: true, error: null, tasks: [] }
      : { checked: true, available: false, error: scenario === 'pmoff' ? 'pm_api_disabled' : 'pm_unavailable', tasks: [] },
    media: { patterns: [['dots', 24], ['grid', 40], ['hex', 56]].map(([n, z]) => ({ name: n, url: `/bg/p/${n}.svg`, w: z, h: z })), backgrounds: [], icons: [],
      limits: { icon_bytes: 262144, background_bytes: 4194304, icons: 64, backgrounds: 12 } },
    notices: [],
  };
}

export function startMock({ port = 0, scenario = 'normal', dist = path.join(here, '..', 'dist') } = {}) {
  const st = makeState(scenario);
  let srev = 1, next = st.tiles.length + 1, taskSeq = 0;
  st.log = [];
  st.hw = JSON.parse(fs.readFileSync(path.join(here, '..', '..', 'docs', 'hw', 'hw-response.sample.json'), 'utf8'));
  const streams = new Set();
  const bump = () => { srev++; st.etag = `W/"s${srev}-c${st.config_rev}"`; };
  const send = (ev, data) => { for (const r of streams) r.write(`event: ${ev}\ndata: ${JSON.stringify(data)}\n\n`); };
  const json = (res, code, obj, extra = {}) => { res.writeHead(code, { 'Content-Type': 'application/json', ...extra }); res.end(JSON.stringify(obj)); };
  const err = (res, code, c, detail) => json(res, code, { error: { code: c, detail } });
  const commit = () => { st.config_rev++; bump(); send('config', { config_rev: st.config_rev }); };
  const timer = scenario === 'normal' ? setInterval(() => {
    const t = st.tiles.find((x) => x.id === 'man:u2');
    if (!t) return;
    t.state = t.state === 'online' ? 'offline' : 'online';
    bump(); send('state', { etag: st.etag, tiles: [t] });
  }, 10000) : null;

  const server = http.createServer((req, res) => {
    const url = new URL(req.url, 'http://x');
    const p = url.pathname;
    let body = '';
    req.on('data', (c) => { body += c; });
    req.on('end', () => {
      if (p.startsWith('/icon/pm/')) {   // dev server: a stand-in for a cached Payload Manager icon
        res.writeHead(200, { 'Content-Type': 'image/png' }); res.end(fs.readFileSync(path.join(here, '..', '..', 'assets', 'icon0.png'))); return;
      }
      if (p.startsWith('/bg/') || p.startsWith('/icon/')) {   // built-ins from assets/ for the dev server
        const mm = p.match(/^\/bg\/p\/([a-z0-9-]+)\.svg$/);
        const f = mm && path.join(here, '..', '..', 'assets', 'patterns', mm[1] + '.svg');
        if (!f || !fs.existsSync(f)) { res.writeHead(404); res.end(); return; }
        res.writeHead(200, { 'Content-Type': 'image/svg+xml' }); res.end(fs.readFileSync(f)); return;
      }
      if (!p.startsWith('/api/')) {
        const f = path.join(dist, p === '/' ? 'index.html' : p.replace(/\.\./g, ''));
        if (!fs.existsSync(f) || !fs.statSync(f).isFile()) { res.writeHead(404); res.end('not found'); return; }
        const ct = { '.html': 'text/html', '.js': 'application/javascript', '.css': 'text/css' }[path.extname(f)] || 'application/octet-stream';
        res.writeHead(200, { 'Content-Type': ct }); res.end(fs.readFileSync(f)); return;
      }
      if (req.method !== 'GET' && req.headers['x-ps5dash-request'] !== '1' && req.headers.origin !== `http://${req.headers.host}`) return err(res, 403, 'forbidden');
      let b = null;
      if (body) { try { b = JSON.parse(body); } catch { return err(res, 400, 'invalid_json', 'parse error'); } }
      const m = p.match(/^\/api\/v1\/tiles\/([^/]+)(\/\w+)?$/);
      if (p === '/api/v1/state' && req.method === 'GET') {
        if (req.headers['if-none-match'] === st.etag) { res.writeHead(304, { ETag: st.etag }); res.end(); return; }
        return json(res, 200, st, { ETag: st.etag });
      }
      if (p === '/api/v1/events') {
        if (scenario === 'flaky') return err(res, 503, 'sse_busy');
        res.writeHead(200, { 'Content-Type': 'text/event-stream', 'Cache-Control': 'no-cache' });
        res.write(`retry: 3000\n\nevent: hello\ndata: ${JSON.stringify({ etag: st.etag })}\n\n`);
        if (url.searchParams.get('hw') === '1' && st.settings.hw_enabled) {
          res.hw = true; st.log.push({ m: 'hw stream' });
          res.write(`event: hw\ndata: ${JSON.stringify(st.hw)}\n\n`);
        }
        streams.add(res); res.on('close', () => streams.delete(res)); return;
      }
      if (p === '/api/v1/hw' && req.method === 'GET') { st.log.push({ m: 'GET hw' }); return st.settings.hw_enabled ? json(res, 200, st.hw) : err(res, 404, 'hw_disabled'); }
      if (p === '/api/v1/hw/reset' && req.method === 'POST') { st.log.push({ m: 'POST hw/reset' }); return json(res, 200, { ok: true }); }
      if (p === '/api/v1/info') return json(res, 200, st.server);
      // server-side picker (ui-fixes-2): a virtual disk
      if (p === '/api/v1/fs' && req.method === 'GET') {
        const q = url.searchParams.get('path') || '', kind = url.searchParams.get('kind') || 'picture';
        st.log.push({ m: 'GET fs', path: q, kind });
        if (q && kind === 'json') {
          const jt = { '/data': [], '/mnt/usb0': [{ name: 'Pics', dir: true }, { name: 'dash.json', size: 900 }], '/mnt/usb0/Pics': [] };
          if (!(q in jt)) return err(res, 404, 'not_found');
          return json(res, 200, { path: q, parent: ['/data', '/mnt/usb0'].includes(q) ? '' : q.slice(0, q.lastIndexOf('/')), entries: jt[q], truncated: false });
        }
        if (!q) return json(res, 200, { roots: [{ path: '/data' }, { path: '/mnt/usb0' }] });
        if (q.includes('..')) return err(res, 400, 'bad_path');
        const tree = { '/data': [], '/mnt/usb0': [{ name: 'Pics', dir: true }],
          '/mnt/usb0/Pics': [{ name: 'sunset.jpg', size: 120000 }, { name: 'huge.png', size: 9000000 }] };
        if (!(q in tree)) return err(res, q.startsWith('/mnt/') || q === '/data' ? 404 : 403, q.startsWith('/mnt/') ? 'not_found' : 'outside');
        const parent = ['/data', '/mnt/usb0'].includes(q) ? '' : q.slice(0, q.lastIndexOf('/'));
        return json(res, 200, { path: q, parent, entries: tree[q], truncated: false });
      }
      if (p === '/api/v1/fs/file') { res.writeHead(200, { 'Content-Type': 'image/png' }); res.end(Buffer.from('89504e470d0a1a0a', 'hex')); return; }
      if (p === '/api/v1/icons/import' && req.method === 'POST') {
        st.log.push({ m: 'POST icon import', path: b && b.path });
        const name = 'u' + (st.media.icons.length + 1) + '.png';
        st.media.icons.push({ name, url: '/icon/' + name }); bump();
        return json(res, 201, { ok: true, name, url: '/icon/' + name, icon: 'upload:' + name });
      }
      if (p === '/api/v1/background/import' && req.method === 'POST') {
        st.log.push({ m: 'POST import', path: b && b.path });
        if (!b || !/^\/mnt\/usb0\/Pics\/sunset\.jpg$/.test(b.path || '')) return err(res, 415, 'unsupported_type', 'JPEG or PNG');
        const name = 'b' + (st.media.backgrounds.length + 1) + '.jpg';
        st.media.backgrounds.push({ name, url: '/bg/u/' + name }); bump();
        return json(res, 201, { ok: true, name, url: '/bg/u/' + name, background: { kind: 'upload', value: name } });
      }
      if (p === '/api/v1/export/fs' && req.method === 'POST') {
        st.log.push({ m: 'POST export/fs', b });
        if (!/^[A-Za-z0-9_-][A-Za-z0-9._-]*\.json$/.test((b && b.name) || '')) return err(res, 400, 'bad_path');
        return json(res, 200, { ok: true, path: b.dir + '/' + b.name });
      }
      if (p === '/api/v1/import/fs' && req.method === 'POST') {
        st.log.push({ m: 'POST import/fs', b });
        if (!/\.json$/.test((b && b.path) || '')) return err(res, 415, 'unsupported_type');
        commit(); return json(res, 200, { ok: true, rev: st.config_rev });
      }
      if (p === '/api/v1/settings/reset' && req.method === 'POST') {
        st.log.push({ m: 'POST settings/reset' });
        const d = makeState().settings; d.port = st.settings.port; st.settings = d;
        commit(); return json(res, 200, { rev: st.config_rev, settings: st.settings });
      }
      if (p === '/api/v1/pm/catalog' && req.method === 'GET') {
        return json(res, 200, { payloads: [{ id: 'ftpsrv', name: 'FTP server', installed: true }, { id: 'transmission-ps5', name: 'Transmission', installed: true }, { id: 'kstuff', name: 'kstuff', installed: false }] });
      }
      if (p === '/api/v1/settings' && req.method === 'PUT') {
        const s = b && b.settings ? b.settings : b || {};
        if (s.theme && !['dark', 'light', 'auto'].includes(s.theme)) return err(res, 422, 'invalid', 'theme: dark|light|auto');
        const bg = s.background ? { ...st.settings.background, ...s.background } : st.settings.background;
        Object.assign(st.settings, s); st.settings.background = bg; st.log.push({ m: 'PUT settings', b: s }); commit(); return json(res, 200, { rev: st.config_rev, settings: st.settings });
      }
      if (p === '/api/v1/tiles' && req.method === 'POST') {
        if (!b || !b.url || !b.name) return err(res, 422, 'invalid', !b || !b.name ? 'name: required' : 'url: required');
        const t = { ...makeState().tiles[0], id: `man:u${next++}`, name: typeof b.name === 'string' ? { en: b.name } : b.name, url: b.url, state: 'checking', order: st.tiles.length };
        st.tiles.push(t); commit(); return json(res, 201, { rev: st.config_rev, tile: t });
      }
      if (m && req.method === 'PATCH') {
        const t = st.tiles.find((x) => x.id === decodeURIComponent(m[1]));
        if (!t) return err(res, 404, 'no_such_tile', m[1]);
        if (b.name) t.name = b.name; if (b.url) t.url = b.url; if (b.check) Object.assign(t.check, b.check); if ('pm_id' in b) t.pm_id = b.pm_id;
        if ('icon' in b) t.icon = b.icon; if ('groupId' in b) t.groupId = b.groupId; if ('hidden' in b) t.hidden = b.hidden;
        if (t.kind !== 'manual' && (b.name || b.url || b.icon || b.check || b.pm_id)) t.edited = true;
        if (t.kind === 'unknown' && (b.name || b.groupId)) t.kind = 'service';
        st.log.push({ m: 'PATCH', id: t.id, b });
        commit(); return json(res, 200, { rev: st.config_rev, tile: t });
      }
      if (m && req.method === 'DELETE') {
        const i = st.tiles.findIndex((x) => x.id === decodeURIComponent(m[1]));
        if (i < 0) return err(res, 404, 'no_such_tile', m[1]);
        st.log.push({ m: 'DELETE', id: st.tiles[i].id }); if (st.tiles[i].kind === 'manual') st.tiles.splice(i, 1); else st.tiles[i].edited = false; commit(); return json(res, 200, { ok: true, rev: st.config_rev });
      }
      if (m && req.method === 'POST') {
        const t = st.tiles.find((x) => x.id === decodeURIComponent(m[1]));
        const act = m[2] && m[2].slice(1);
        if (!t) return err(res, 404, 'no_such_tile', m[1]);
        if (!st.pldmgr.available) return err(res, 503, st.pldmgr.error || 'pm_unavailable');
        if (act === 'stop') {
          st.log.push({ m: 'POST stop', id: t.id });
          if (!t.actions.stop) return err(res, 409, 'not_stoppable');
          t.state = 'offline'; t.actions.stop = false; t.actions.launch = true; bump(); send('state', { etag: st.etag, tiles: [t] });
          return json(res, 200, { ok: true, stopped: 1 });
        }
        if (act !== 'launch') return err(res, 404, 'not_found');
        if (!t.actions.launch) return err(res, 409, 'already_running');
        st.log.push({ m: 'POST ' + act, id: t.id });
        const id = 't' + (++taskSeq), ev = (status, extra = {}) => send('task', { id, tile: t.id, pm_id: t.pm_id, action: act, status, elapsed_s: extra.e || 0, code: null, ...extra });
        ev('running'); t.pm.task = act; t.actions.launch = false; bump();
        let e = 0; const iv = setInterval(() => { e += 1; ev('running', { e }); }, 1000);
        setTimeout(() => {
          clearInterval(iv); t.pm.task = null;
          t.state = 'online'; ev('done', { e });
          bump(); send('pldmgr', {});
        }, st.launchMs || 500);
        return json(res, 202, { ok: true, task: id });
      }
      if (p === '/api/v1/config' && req.method === 'GET') return json(res, 200, { schema_version: 2, rev: st.config_rev, settings: st.settings, groups: st.groups, tiles: st.tiles.map((t) => ({ id: t.id, order: t.order, groupId: t.groupId })) });
      if (p === '/api/v1/config' && req.method === 'PUT') {
        if (b.rev !== st.config_rev) return err(res, 409, 'rev_conflict');
        st.log.push({ m: 'PUT config', b });
        st.groups = b.groups || [];
        if (!(b.tiles || []).length) st.tiles = st.tiles.filter((t) => t.kind !== 'manual');
        commit(); return json(res, 200, { ok: true, rev: st.config_rev });
      }
      if (p === '/api/v1/layout' && req.method === 'PUT') {
        st.log.push({ m: 'PUT layout', b });
        if (b.groups) st.groups = b.groups;
        for (const c of b.tiles || []) { const t = st.tiles.find((x) => x.id === c.id); if (t) { t.order = c.order; t.groupId = c.groupId; } }
        for (const t of st.tiles) if (!st.groups.some((g) => g.id === t.groupId)) t.groupId = null;
        commit(); return json(res, 200, { ok: true, rev: st.config_rev });
      }
      if (p === '/api/v1/scan' && req.method === 'POST') {
        st.scans = (st.scans || 0) + 1; st.lastScanMode = b && b.mode;
        return json(res, 202, { ok: true, started: true, mode: b && b.mode, scan: { ...st.scan, status: 'running', mode: b && b.mode, done: 10, total: 100 } });
      }
      if (p === '/api/v1/shortcut' && req.method === 'POST') { st.shortcutAction = b && b.action; return json(res, 202, st.shortcut); }
      err(res, 404, 'not_found');
    });
  });
  return new Promise((resolve) => server.listen(port, '127.0.0.1', () => resolve({
    port: server.address().port, state: st, streams,
    sendHw: (groups) => { Object.assign(st.hw.groups, groups); for (const r of streams) if (r.hw) r.write(`event: hw\ndata: ${JSON.stringify({ schema: 1, groups })}\n\n`); },
    close: () => { if (timer) clearInterval(timer); for (const r of streams) r.end(); server.closeAllConnections(); server.close(); },
  })));
}

if (process.argv[1] && process.argv[1].endsWith('mock-server.mjs')) {
  const arg = (k, d) => { const i = process.argv.indexOf(k); return i > 0 ? process.argv[i + 1] : d; };
  startMock({ port: +arg('--port', 3000), scenario: arg('--scenario', 'normal') }).then((m) => console.log(`mock ps5-dash on http://127.0.0.1:${m.port}/`));
}
