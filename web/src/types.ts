// SPDX-License-Identifier: GPL-3.0-or-later
// API types (contract: docs/API.md, JSON schemas: docs/schemas/). Shared by the UI and the mock server.
export type LangMap = { [lang: string]: string };
export type TileState = 'online' | 'offline' | 'checking' | 'unknown';
export type CheckType = 'http' | 'tcp' | 'none';

export interface Check { type: CheckType; port: number; path: string; expect: number[] }

export interface Tile {
  id: string;
  name: LangMap | null;
  icon: string | null;
  url: string;
  state: TileState;
  rttMs: number | null;
  lastStatus: number | null;
  version: string | null;
  source: 'manual' | 'signature';
  signatureId: string | null;
  check: Check;
  pinned: boolean;
  hidden: boolean;
  order: number;
  groupId: string | null;
  actions: { open: boolean; launch: boolean; update: boolean; edit: boolean };
}

export interface Settings {
  port: number;
  lang: 'auto' | 'en' | 'ru';
  theme: 'dark' | 'light' | 'auto';
  accent: string;
  tile_size: 's' | 'm' | 'l';
  background: { kind: string; value: string; fit: string; dim: number };
  health_interval_s: number;
  scan_interval_s: number;
  show_offline: boolean;
  show_unknown: boolean;
  scan: { extra_ports: number[]; exclude_ports: number[] };
}

export interface Notice { code: string; detail: string }

export interface ServerInfo {
  app: string; version: string; platform: string; port: number; base_port: number;
  fallback_port: boolean; took_over: boolean; uptime: number; dev_mode: boolean; config_readonly: boolean; signatures: number;
}

export interface Group { id: string; name: LangMap; order: number; collapsed: boolean }

export interface State {
  etag: string;
  config_rev: number;
  server: ServerInfo;
  settings: Settings;
  groups: Group[];
  tiles: Tile[];
  scan: { available: boolean; status: string };
  pldmgr: { available: boolean };
  notices: Notice[];
}

/** SSE "state" event: changed tiles only */
export interface StatePatch { etag: string; tiles: Tile[] }

/** body of POST /tiles and PATCH /tiles/{id} */
export interface TileInput {
  name?: LangMap; url?: string; signatureId?: string | null; icon?: string | null;
  check?: Partial<Check>; pinned?: boolean; hidden?: boolean; order?: number; groupId?: string | null;
}

export interface ApiErrorBody { error: { code: string; detail?: string } }
