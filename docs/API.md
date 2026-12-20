# ps5-dash REST API `/api/v1` (contract, M1 + M4)

Changed only in `main`. Types: `web/src/types.ts` (UI + mock server), JSON schemas: `docs/schemas/`.
Base: `http://<console-ip>:<port>/api/v1/`, port 10000 (fallback 10001–10009, see `server.fallback_port`).

## Conventions
- JSON UTF-8 everywhere; request bodies up to 64 KB, headers up to 8 KB; `Transfer-Encoding: chunked` → 400.
- **Errors**: HTTP status + `{"error": {"code": "<code>", "detail": "<text, optional>"}}`. The client translates
  `code` (`err.<code>` in `web/locales/*.json`) and shows `detail` as is.
- **Mutations** (everything except GET/HEAD) — CSRF check like Payload Manager: `Sec-Fetch-Site: cross-site` → 403;
  `Origin` present → must be exactly `http://<Host>`; else `Referer` present → `http://<Host>/…`; else header
  `X-PS5Dash-Request: 1`. Not authentication: anyone on the LAN can use the API (the phone must work).
- **rev**: the config revision. Mutations may send `"rev": N`; if it is not the current one → `409 rev_conflict`
  (`PUT config` requires it: `428 rev_required`). Every successful change increments it and sends SSE `config`.
- `{host}` in tile URLs is substituted by the client with the host the page was opened with.

| code | status | meaning |
|---|---|---|
| `invalid_json` | 400 | body is not a JSON object (`detail`: offset + reason) |
| `bad_request` / `header_too_large` / `body_too_large` | 400 / 431 / 413 | request-level limits |
| `forbidden` | 403 | CSRF check failed |
| `not_found` / `no_such_tile` | 404 | unknown path / tile id |
| `method_not_allowed` | 405 | |
| `rev_conflict` / `duplicate` / `too_many_tiles` / `config_readonly` | 409 | |
| `invalid` | 422 | validation failed, `detail` names the field (`url: http://host[:port]/path …`) |
| `rev_required` | 428 | `PUT config` without `rev` |
| `save_failed` | 500 | config.json could not be written (`detail`: step + errno); memory state unchanged |
| `not_implemented` | 501 | stub of a later milestone (`detail` says which) |
| `busy` / `sse_busy` | 503 | no free worker / more than 6 event streams (client falls back to polling) |

## Endpoints
| Method, path | Request | Response |
|---|---|---|
| `GET state` | `If-None-Match` optional | 200 `State` + `ETag: W/"s<state rev>-c<config rev>"`, or 304 |
| `GET events` | — | SSE stream (below) |
| `GET info` | — | 200 `ServerInfo` |
| `GET settings` | — | 200 `{rev, settings}` |
| `PUT settings` | `{settings?: Partial<Settings>, rev?}` or bare `Partial<Settings>` (merged) | 200 `{rev, settings}` · 409 · 422 |
| `GET config` | — | 200 config.json document (`docs/schemas/config.schema.json`) |
| `PUT config` | full config with `rev` | 200 `{ok, rev}` · 409 · 422 · 428 |
| `GET export` | — | config.json as attachment `ps5-dash-config.json` |
| `POST import` | config document (any schema_version ≤ 1, migrated; `rev` ignored) | 200 `{ok, rev}` · 422 |
| `POST tiles` | `TileInput` (or `{tile: TileInput, rev?}`); manual: `name` + `url` required | 201 `{rev, tile}`; id `man:u<N>` (or `sig:<signatureId>`) |
| `PATCH tiles/{id}` | partial `TileInput`; `id` URL-encoded (`man%3Au1` or `man:u1`) | 200 `{rev, tile}` · 404 · 422 |
| `DELETE tiles/{id}` | — | 200 `{ok, rev}` · 404 |
| `POST tiles/{id}/launch`, `…/update` | optional `?slot=<slot key>` (URL-encoded, from `tile.pm.slots`) | 202 `{ok, task}` — result via SSE `task`; 503 `pm_unavailable`/`pm_api_disabled`/`pm_too_old`; 409 `not_installed`/`already_running`/`busy`/`no_update`/`ambiguous_slot`/`pm_status_unknown`/`no_pm_id`; 400 `bad_slot`; 404 `no_such_tile` |
| `POST pm/refresh` | — | 202 (info + `status?refresh=1` for every pm_id in the background) · 409 `busy` |
| `POST icons` | raw PNG/SVG body (≤ 256 KB, ≤ 1024×1024; SVG without script/handlers/external refs) | 201 `{ok, name: "u<N>.png", url, icon: "upload:u<N>.png"}` · 413 `body_too_large` · 415 `unsupported_type` · 422 `unsafe_svg`/`too_big_dimensions` · 409 `too_many_icons` (64) |
| `DELETE icons/{name}` | — | 200 · 400 `bad_name` · 404 |
| `POST background` | raw JPEG/PNG body (≤ 4 MB, ≤ 8192 px) | 201 `{ok, name: "b<N>.jpg", url, background: {kind: "upload", value}}` · 413 · 415 · 422 · 409 `too_many_backgrounds` (12) |
| `DELETE backgrounds/{name}` | — | 200 (if it was the current background, settings fall back to the default colour) · 400 `bad_name` · 404 |
| `GET diag` | — | attachment `ps5-dash-diag.json`: server, notices, tile count, SSE clients, log tail |
| `POST scan` · `GET/POST shortcut` | — | 501 `not_implemented` (M2) |
| `POST shutdown` | — | 202; used by a newer copy to take the port over (single instance) |
| `GET /`, `/index.html`, `/assets/*` | — | embedded UI: gzip if `Accept-Encoding: gzip`, `ETag` + 304; HTML `no-cache`, `app-<hash>.*` immutable 1 year. Dev: files in `/data/ps5-dash/www/` override (notice `dev_mode`) |
| `GET /bg/b/<name>.jpg` · `/bg/p/<name>.svg` · `/bg/u/b<N>.jpg\|png` · `/icon/u<N>.png\|svg` | — | built-in photos (from `/data/ps5-dash/bg/` if present, else embedded), patterns (embedded), uploads; `ETag`/304; SVG with `Content-Security-Policy: default-src 'none'; sandbox` and `nosniff`. Names are validated strictly (no paths) |

Body limits: 64 KB by default, `POST icons` 256 KB, `POST background` 4 MB, `POST import`/`PUT config` 1 MB
(larger `Content-Length` → 413 before the body is read). Uploads are the raw file; the type is taken from the
content (magic bytes / SVG root), never from the name; stored names are generated by the server.

## Payload Manager (M4)
ps5-dash talks to PM at `http://<console LAN IP>:8084/api/v1/` (owner rule: the interface address, loopback only
if no interface is up; `host_ip` in `server`), with `X-PLDMGR-Request: 1`, `Host: <ip>:8084` and no Origin —
the browser cannot (PM rejects foreign Origin). `GET info` at start and every 10 min; `GET status?id=` for every
pm_id of the tiles (cache; also after each config change), `refresh=1` only on `POST pm/refresh`.
Buttons (`tile.actions`, decided by the server): `launch` = API usable && installed && tile **not online** (hidden
while it runs; also hidden 20 s after a successful launch); `update` = API usable && some slot `update_available &&
updatable`. Both hidden while a task of the tile runs. Timeouts: launch 30 s, update 180 s, status 20 s/90 s.
`state.pldmgr`: `{checked, available, reachable, enabled, api, version, error, detail, host, port, checked_at,
refreshed_at, refreshing, watched, tasks: [{id, tile, action}]}`; `error` = `pm_unavailable` (no answer on 8084),
`pm_api_disabled` (UI: “turn on the API in PM settings”), `pm_too_old` (api < 1).
`tile.pm`: `{id, known, installed, error, task, slots: [{slot, kind, installed_version, latest_version,
update_available, updatable, reason, stale}], installed_version, latest_version, update_available, stale}`.
Task errors (`code` in SSE `task`) are PM's own codes (`busy`, `ambiguous_slot`, `not_installed`, `not_in_catalog`,
`local_slot`, `source_removed`, `not_allowed`, `download_failed`, `launch_failed`, `internal_error`, `bad_request`,
`forbidden`, `api_disabled`, `not_found`) or `pm_timeout`/`pm_unavailable`/`pm_bad_reply`; the UI has a text for each.

## State (`GET state`)
```json
{ "etag": "W/\"s12-c3\"", "config_rev": 3,
  "server": { "app": "ps5-dash", "version": "…", "platform": "ps5", "port": 10000, "base_port": 10000,
              "fallback_port": false, "took_over": false, "uptime": 42, "dev_mode": false,
              "config_readonly": false, "signatures": 73, "host_ip": "192.168.1.20" },
  "settings": { …config.settings… }, "groups": [],
  "tiles": [ { "id": "man:u1", "name": {"en": "NAS", "ru": "NAS"}, "icon": null, "url": "http://{host}:8080/",
               "state": "online", "rttMs": 3, "lastStatus": null, "version": null, "source": "manual",
               "signatureId": null, "check": {"type": "http", "port": 8080, "path": "/", "expect": []},
               "pinned": true, "hidden": false, "order": 0, "groupId": null,
               "pm_id": null, "pm": null,
               "actions": {"open": true, "launch": false, "update": false, "edit": true} } ],
  "scan": {"available": false, "status": "idle"}, "pldmgr": {"available": true, "version": "0.6.5", "…": "…"},
  "media": {"photos": [{"name": "bokeh", "url": "/bg/b/bokeh.jpg", "title": "…", "author": "…"}],
            "patterns": [{"name": "hex", "url": "/bg/p/hex.svg"}], "backgrounds": [], "icons": [],
            "limits": {"icon_bytes": 262144, "background_bytes": 4194304, "icons": 64, "backgrounds": 12}},
  "notices": [ {"code": "fallback_port", "detail": "port 10000 is busy, using 10001"} ] }
```
- `state`: `checking` (new/changed check, not yet run) · `online` · `offline` · `unknown` (check `none`).
- `lastStatus` (offline only): last HTTP status, `-1` refused, `-2` timeout, `-3` malformed reply.
- Notice codes: `fallback_port`, `config_from_bak`, `config_broken`, `config_newer`, `dev_mode`,
  `signatures_invalid`, `health_failed`, `pldmgr_failed`.
- Settings added in M4: `background.blur` (0–20 px), `tile_alpha` (40–100 %); `background.value` is validated per kind.
- Built-in photos: when the ELF embeds them (`BG_EMBED=1`, default) the first start writes them to
  `/data/ps5-dash/bg/`; an ELF built with `BG_EMBED=0` lists and serves only what is in that directory.

## Health checks
On 127.0.0.1 (the console itself): `tcp` = connect, `http` = `GET path`, only the status line is read; ok = status in
`expect`, or any status < 500 if `expect` is empty. Timeout 1.5 s. Online tiles every `health_interval_s` (5 s),
offline ones every 30 s. Hysteresis: a failed check of an online tile is retried after 1 s; the second failure in a
row makes it offline (a stopped service is offline after ≤ interval + ~2.5 s; one dropped connect does not blink).

## SSE (`GET events`)
`retry: 3000`, then events (one-line JSON data), heartbeat comment `: ping` every 15 s:
- `hello` `{etag}` — on connect; the client reloads `state` if its etag differs.
- `state` `{etag, tiles: [Tile]}` — tiles whose status/rtt changed (replace by id).
- `config` `{config_rev}` — configuration changed: reload `state`.
- `resync` `{}` — the client fell more than 64 events behind: reload `state`.
- `toast` `{code}` — reserved (M2+).
- `task` `{id, tile, pm_id, action: launch|update, status: running|done|error, elapsed_s, code, updated?, version?,
  previous_version?}` — Payload Manager task: `running` at start and about every 2 s, then `done`/`error`.
- `pldmgr` `{}` — PM status/cache changed: reload `state`. `media` `{}` — uploads changed: reload `state`.
Fallback without EventSource or after 3 stream errors: `GET state` every 5 s with `If-None-Match`.
