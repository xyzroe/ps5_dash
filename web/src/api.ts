// SPDX-License-Identifier: GPL-3.0-or-later
// XHR client (works on every WebKit; fetch is not needed). Mutations carry X-PS5Dash-Request: 1 (CSRF marker).
import { FsList, Group, HwDoc, PmCatalog, Settings, State, Tile, TileInput, ScanStatus, ShortcutStatus } from './types';

export class ApiError extends Error {
  status: number; code: string; detail: string;
  constructor(status: number, code: string, detail: string) {
    super(code + (detail ? ': ' + detail : ''));
    this.status = status; this.code = code; this.detail = detail;
  }
}

export interface Resp<T> { status: number; data: T; etag: string | null }

export function request<T>(method: string, path: string, body?: unknown, etag?: string): Promise<Resp<T>> {
  return new Promise(function (resolve, reject) {
    const x = new XMLHttpRequest();
    x.open(method, '/api/v1/' + path, true);
    x.timeout = 10000;
    if (method !== 'GET') x.setRequestHeader('X-PS5Dash-Request', '1');
    if (body !== undefined) x.setRequestHeader('Content-Type', 'application/json');
    if (etag) x.setRequestHeader('If-None-Match', etag);
    x.onload = function () {
      let data: any = null;
      try { data = x.responseText ? JSON.parse(x.responseText) : null; } catch (e) { data = null; }
      if (x.status >= 200 && x.status < 400) { resolve({ status: x.status, data: data, etag: x.getResponseHeader('ETag') }); return; }
      const err = data && data.error ? data.error : {};
      reject(new ApiError(x.status, typeof err === 'string' ? err : err.code || 'http_' + x.status, err.detail || ''));
    };
    x.onerror = function () { reject(new ApiError(0, 'network', '')); };
    x.ontimeout = function () { reject(new ApiError(0, 'timeout', '')); };
    x.send(body === undefined ? null : JSON.stringify(body));
  });
}

export const api = {
  state: (etag?: string) => request<State>('GET', 'state', undefined, etag),
  addTile: (t: TileInput) => request<{ rev: number; tile: Tile }>('POST', 'tiles', t),
  patchTile: (id: string, t: TileInput) => request<{ rev: number; tile: Tile }>('PATCH', 'tiles/' + encodeURIComponent(id), t),
  deleteTile: (id: string) => request<{ ok: boolean; rev: number }>('DELETE', 'tiles/' + encodeURIComponent(id)),
  putSettings: (s: Partial<Settings>) => request<{ rev: number; settings: Settings }>('PUT', 'settings', s),
  scan: (mode: 'quick' | 'full') => request<{ ok: boolean; started: boolean; scan: ScanStatus }>('POST', 'scan', { mode: mode }),
  /** places of tiles (found services too) and, if given, the group list */
  putLayout: (l: { tiles?: { id: string; order: number; groupId: string | null }[]; groups?: Group[] }) => request<{ ok: boolean; rev: number }>('PUT', 'layout', l),
  shortcut: (action: 'reinstall' | 'remove') => request<ShortcutStatus>('POST', 'shortcut', { action: action }),
  importConfig: (cfg: unknown) => request<{ ok: boolean; rev: number }>('POST', 'import', cfg),
  getConfig: () => request<any>('GET', 'config'),
  putConfig: (cfg: unknown) => request<{ ok: boolean; rev: number }>('PUT', 'config', cfg),
  launch: (id: string, slot?: string) =>
    request<{ ok: boolean; task: string }>('POST', 'tiles/' + encodeURIComponent(id) + '/launch' + (slot ? '?slot=' + encodeURIComponent(slot) : '')),
  stop: (id: string) => request<{ ok: boolean; stopped?: number; stopping?: boolean }>('POST', 'tiles/' + encodeURIComponent(id) + '/stop'),
  hw: () => request<HwDoc>('GET', 'hw'),
  hwReset: () => request<{ ok: boolean }>('POST', 'hw/reset'),
  pmCatalog: () => request<PmCatalog>('GET', 'pm/catalog'),
  resetSettings: () => request<{ rev: number; settings: Settings }>('POST', 'settings/reset'),
  exportFs: (dir: string, name: string) => request<{ ok: boolean; path: string }>('POST', 'export/fs', { dir: dir, name: name }),
  importFs: (path: string) => request<{ ok: boolean; rev: number }>('POST', 'import/fs', { path: path }),
  uploadIcon: (f: Blob) => upload<{ ok: boolean; name: string; url: string; icon: string }>('icons', f),
  uploadBackground: (f: Blob) => upload<{ ok: boolean; name: string; url: string }>('background', f),
  fsList: (path: string, kind?: 'picture' | 'json') =>
    request<FsList>('GET', 'fs' + (path ? '?path=' + encodeURIComponent(path) + (kind && kind !== 'picture' ? '&kind=' + kind : '') : '')),
  importBackground: (path: string) => request<{ ok: boolean; name: string; url: string }>('POST', 'background/import', { path: path }),
  importIcon: (path: string) => request<{ ok: boolean; name: string; url: string; icon: string }>('POST', 'icons/import', { path: path }),
  deleteBackground: (name: string) => request<{ ok: boolean }>('DELETE', 'backgrounds/' + encodeURIComponent(name)),
  deleteIcon: (name: string) => request<{ ok: boolean }>('DELETE', 'icons/' + encodeURIComponent(name)),
};

/** raw file body (no multipart): the server decides the type by content */
export function upload<T>(path: string, f: Blob): Promise<Resp<T>> {
  return new Promise(function (resolve, reject) {
    const x = new XMLHttpRequest();
    x.open('POST', '/api/v1/' + path, true);
    x.timeout = 120000;
    x.setRequestHeader('X-PS5Dash-Request', '1');
    x.setRequestHeader('Content-Type', f.type || 'application/octet-stream');
    x.onload = function () {
      let data: any = null;
      try { data = x.responseText ? JSON.parse(x.responseText) : null; } catch (e) { data = null; }
      if (x.status >= 200 && x.status < 300) { resolve({ status: x.status, data: data, etag: null }); return; }
      const err = data && data.error ? data.error : {};
      reject(new ApiError(x.status, err.code || 'http_' + x.status, err.detail || ''));
    };
    x.onerror = function () { reject(new ApiError(0, 'network', '')); };
    x.ontimeout = function () { reject(new ApiError(0, 'timeout', '')); };
    x.send(f);
  });
}
