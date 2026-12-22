// SPDX-License-Identifier: GPL-3.0-or-later
// API types (contract: docs/API.md, JSON schemas: docs/schemas/). Shared by the UI and the mock server.
export type LangMap = { [lang: string]: string };
export type TileState = 'online' | 'offline' | 'checking' | 'unknown' | 'starting' | 'stopping' | 'failed';
/** http: GET path; a service that accepts but answers no HTTP counts as online (server health.c); none: off */
export type CheckType = 'http' | 'none';

export interface Check { type: CheckType; port: number; path: string; expect: number[] }

/** another open web port of the same service (signature child port, e.g. Transmission 9092) */
export interface TileLink { port: number; url: string; name: LangMap | null }

export interface Tile {
  id: string;
  name: LangMap | null;
  icon: string | null;
  url: string;
  state: TileState;
  lastStatus: number | null;
  /** manual: added by hand; service: recognised; unknown: an open port nobody named yet (own collapsed group) */
  kind: 'manual' | 'service' | 'unknown';
  /** the user changed something about a found service (DELETE drops the edits) */
  edited: boolean;
  /** the service as the scanner sees it, if it does */
  discovery?: Discovery;
  signatureId: string | null;
  check: Check;
  hidden: boolean;
  order: number;
  groupId: string | null;
  /** what the server allows now: launch = installed in Payload Manager and not running; stop = running with a known
   *  process; found services are hidden, tiles added by hand are deleted. Editing is always possible. */
  actions: { open: boolean; launch: boolean; stop: boolean; hide: boolean; delete: boolean };
  /** Payload Manager binding (signature pm_id or manual); pm = cached PM status, null without pm_id */
  pm_id?: string | null;
  pm?: TilePm | null;
  /** the payload's icon from Payload Manager, cached by the server (/icon/pm/<key>.<ext>), null if none */
  pm_icon?: string | null;
  /** child ports of the service that a browser can open; shown as link buttons on the tile */
  links?: TileLink[];
}
export interface PmSlot { slot: string; kind: string }
export interface TilePm { id: string; known: boolean; installed: boolean; error: string | null; task: 'launch' | null; slots: PmSlot[] }
/** GET /api/v1/pm/catalog: what Payload Manager can offer for a tile binding */
export interface PmCatalog { payloads: { id: string; name: string; installed: boolean }[] }
export interface PmState {
  checked?: boolean; available: boolean;
  error?: 'pm_unavailable' | 'pm_api_disabled' | 'pm_too_old' | null; tasks?: { id: string; tile: string; action: string }[];
}
export interface MediaItem { name: string; url: string; w?: number; h?: number }
export interface MediaState {
  patterns: MediaItem[]; backgrounds: MediaItem[]; icons: MediaItem[];
  limits: { icon_bytes: number; background_bytes: number; icons: number; backgrounds: number };
}
/** SSE "task": progress / result of a launch through Payload Manager */
export interface TaskEvent {
  id: string; tile: string; pm_id: string; action: 'launch' | 'stop'; status: 'running' | 'done' | 'error'; elapsed_s: number; code: string | null;
}

export interface Settings {
  port: number;
  lang: 'auto' | 'en' | 'ru';
  theme: 'dark' | 'light' | 'auto';
  accent: string;
  tile_size: 's' | 'm' | 'l';
  background: { kind: 'color' | 'pattern' | 'upload'; value: string; fit: 'cover' | 'contain' | 'tile'; dim: number; blur?: number; scale?: number };
  tile_alpha?: number;
  header_color?: string;   // 'auto' | #rrggbb
  /** default tile icon: Payload Manager's icon of the payload, or a built-in glyph by keywords */
  icon_source?: 'pm' | 'builtin';
  health_interval_s: number;
  scan_interval_s: number;
  show_offline: boolean;
  /** "PS5 status" page and its sensors */
  hw_enabled?: boolean;
  scan: { extra_ports: number[]; exclude_ports: number[] };
}

export interface Discovery {
  port: number; kind: 'http' | 'banner' | 'tcp'; inactive: boolean; present: boolean; title: string | null;
}
export interface ScanStatus {
  available: boolean; status: 'idle' | 'running' | string; mode?: 'quick' | 'full' | null;
  done?: number; total?: number; found?: number; new?: number; lastAt?: number | null; lastMs?: number;
  intervalS?: number; services?: number; hostIp?: string; network?: boolean;
}
export interface ShortcutStatus {
  titleId: string; state: string; present: boolean; port: number | null; ip: string | null; deeplink: string | null;
  error: string | null; hung: boolean; at: number | null;
}
export interface Notice { code: string; detail: string }

export interface ServerInfo {
  app: string; version: string; platform: string; port: number; base_port: number;
  fallback_port: boolean; took_over: boolean; uptime: number; dev_mode: boolean; config_readonly: boolean; signatures: number;
  /** console LAN address (interface); links and host:port use it, not location.hostname; network=false: no interface (loopback fallback) */
  host_ip?: string; network?: boolean;
  /** project page (build constant REPO_URL) for the footer */
  repo?: string;
}

export interface Group { id: string; name: LangMap; order: number; collapsed: boolean }

export interface State {
  etag: string;
  config_rev: number;
  server: ServerInfo;
  settings: Settings;
  groups: Group[];
  tiles: Tile[];
  scan: ScanStatus;
  shortcut?: ShortcutStatus;
  pldmgr: PmState;
  media?: MediaState;
  notices: Notice[];
}

/** GET hw / SSE "hw" (docs/schemas/hw.schema.json); at = client time of arrival */
export interface HwGroup { status: 'ok' | 'pending' | 'stale' | 'unavailable'; reason?: string; age_ms?: number; at?: number }
export interface HwGroups { [group: string]: HwGroup }
export interface HwDoc { schema: number; groups: HwGroups }

/** SSE "state" event: changed tiles only */
export interface StatePatch { etag: string; tiles: Tile[] }

/** body of POST /tiles and PATCH /tiles/{id} */
export interface TileInput {
  name?: LangMap; url?: string; signatureId?: string | null; icon?: string | null;
  check?: Partial<Check>; pm_id?: string | null; hidden?: boolean; order?: number; groupId?: string | null;
}

export interface ApiErrorBody { error: { code: string; detail?: string } }

/** GET /api/v1/fs: server-side picker (roots without path, else a folder) */
export interface FsEntry { name: string; dir?: boolean; size?: number }
export interface FsList { roots?: { path: string }[]; path?: string; parent?: string; entries?: FsEntry[]; truncated?: boolean }
