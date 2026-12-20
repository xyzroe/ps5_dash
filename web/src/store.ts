// SPDX-License-Identifier: GPL-3.0-or-later
// State reducer (pure, tested with node:test): full state from GET state, per-tile patches from SSE "state".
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

/** tiles to show, in order: hidden ones never, offline ones only if settings.show_offline, found tiles not seen
 *  for 24 h (discovery.inactive) only in the "inactive" group (inactiveTiles) */
export function visibleTiles(s: State): Tile[] {
  return s.tiles
    .filter(function (t) { return !t.hidden && !(t.discovery && t.discovery.inactive) && (s.settings.show_offline || t.state !== 'offline'); })
    .sort(function (a, b) { return a.order - b.order || (a.id < b.id ? -1 : 1); });
}

/** {host} in tile URLs = the address this page was opened with (works on the console and from a phone) */
export function resolveUrl(url: string, host: string): string { return url.split('{host}').join(host); }

export function inactiveTiles(s: State): Tile[] {
  return s.tiles.filter(function (t) { return !t.hidden && !!t.discovery && t.discovery.inactive; });
}

/** host for tile links and host:port: always the console interface address from the server (owner rule:
 *  services may listen on the interface only, loopback is not used); the page host only when the server reports
 *  no network (hostIp undefined) */
export function linkHost(pageHost: string, hostIp: string | undefined): string {
  return hostIp ? hostIp : pageHost;
}

export function countByState(tiles: Tile[]): { online: number; offline: number } {
  let on = 0, off = 0;
  for (let i = 0; i < tiles.length; i++) { if (tiles[i].state === 'online') on++; else if (tiles[i].state === 'offline') off++; }
  return { online: on, offline: off };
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
