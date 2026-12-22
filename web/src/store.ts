// SPDX-License-Identifier: GPL-3.0-or-later
// State reducer (pure, tested with node:test): full state from GET state, per-tile patches from SSE "state".
import { pickName, t } from './i18n';
import { State, StatePatch, Tile } from './types';

export function applyPatch(s: State, p: StatePatch): State {
  const byId: { [id: string]: Tile } = {};
  for (let i = 0; i < p.tiles.length; i++) byId[p.tiles[i].id] = p.tiles[i];
  const tiles = s.tiles.map(function (t) { return byId[t.id] || t; });
  const out: State = {} as State;
  for (const k in s) (out as any)[k] = (s as any)[k];
  out.tiles = tiles;
  out.etag = p.etag;
  return out;
}

/** tiles of the home page, in order: no hidden ones, stopped ones only if settings.show_offline. Services that are gone
 *  for a day (discovery.inactive) stay only when they can be launched. */
export function visibleTiles(s: State): Tile[] {
  return byOrder(s.tiles.filter(function (t) {
    return !t.hidden && t.kind !== 'unknown' && !(t.discovery && t.discovery.inactive && !t.actions.launch) &&
      (s.settings.show_offline || t.state !== 'offline');
  }));
}

/** unrecognised services that answer now (collapsed group at the end) */
export function unknownTiles(s: State): Tile[] {
  return byOrder(s.tiles.filter(function (t) { return !t.hidden && t.kind === 'unknown' && t.state !== 'offline'; }));
}

export function hiddenTiles(s: State): Tile[] { return byOrder(s.tiles.filter(function (t) { return t.hidden; })); }

function byOrder(a: Tile[]): Tile[] { return a.sort(function (x, y) { return x.order - y.order || (x.id < y.id ? -1 : 1); }); }

/** {host} in tile URLs = the address this page was opened with (works on the console and from a phone) */
export function resolveUrl(url: string, host: string): string { return url.split('{host}').join(host); }

/** host for tile links and host:port: always the console interface address from the server (owner rule:
 *  services may listen on the interface only, loopback is not used); the page host only when the server reports
 *  no network (hostIp undefined) */
export function linkHost(pageHost: string, hostIp: string | undefined): string {
  return hostIp ? hostIp : pageHost;
}

/** pure: "<scheme>://<host>:<port><path>" -> parts (the tile form asks only port + path; host stays {host}) */
export function splitUrl(url: string): { scheme: string; host: string; port: number | null; path: string } {
  const m = /^([a-z][a-z0-9+.-]*):\/\/([^/:?#]+)(?::(\d+))?([^#]*)$/i.exec(url || '');
  if (!m) return { scheme: 'http', host: '{host}', port: null, path: '/' };
  return { scheme: m[1].toLowerCase(), host: m[2], port: m[3] ? parseInt(m[3], 10) : null, path: m[4] || '/' };
}

/** pure: parts -> url; the path always starts with "/" */
export function buildUrl(scheme: string, host: string, port: number, path: string): string {
  const p = (path || '/').trim();
  return (scheme || 'http') + '://' + (host || '{host}') + ':' + port + (p.charAt(0) === '/' ? p : '/' + p);
}

/** display name; an unrecognised service without an own name is called by its port */
export function tileName(tile: Tile): string {
  if (!tile.name && tile.kind === 'unknown') return t('disc.unknown', { port: tile.check.port });
  return pickName(tile.name, tile.id);
}
