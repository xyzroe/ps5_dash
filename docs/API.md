# ps5-dash REST API `/api/v1` (contract, M1)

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
| `POST tiles/{id}/launch`, `…/update` | — | 501 (M4, via Payload Manager) |
| `GET diag` | — | attachment `ps5-dash-diag.json`: server, notices, tile count, SSE clients, log tail |
| `POST scan` · `POST pm/refresh` · `POST icons` · `POST background` · `DELETE backgrounds/{name}` · `GET/POST shortcut` | — | 501 `not_implemented` (M2/M4) |
| `POST shutdown` | — | 202; used by a newer copy to take the port over (single instance) |
| `GET /`, `/index.html`, `/assets/*` | — | embedded UI: gzip if `Accept-Encoding: gzip`, `ETag` + 304; HTML `no-cache`, `app-<hash>.*` immutable 1 year. Dev: files in `/data/ps5-dash/www/` override (notice `dev_mode`) |

## State (`GET state`)
```json
{ "etag": "W/\"s12-c3\"", "config_rev": 3,
  "server": { "app": "ps5-dash", "version": "…", "platform": "ps5", "port": 10000, "base_port": 10000,
              "fallback_port": false, "took_over": false, "uptime": 42, "dev_mode": false,
              "config_readonly": false, "signatures": 73 },
  "settings": { …config.settings… }, "groups": [],
  "tiles": [ { "id": "man:u1", "name": {"en": "NAS", "ru": "NAS"}, "icon": null, "url": "http://{host}:8080/",
               "state": "online", "rttMs": 3, "lastStatus": null, "version": null, "source": "manual",
               "signatureId": null, "check": {"type": "http", "port": 8080, "path": "/", "expect": []},
               "pinned": true, "hidden": false, "order": 0, "groupId": null,
               "actions": {"open": true, "launch": false, "update": false, "edit": true} } ],
  "scan": {"available": false, "status": "idle"}, "pldmgr": {"available": false},
  "notices": [ {"code": "fallback_port", "detail": "port 10000 is busy, using 10001"} ] }
```
- `state`: `checking` (new/changed check, not yet run) · `online` · `offline` · `unknown` (check `none`).
- `lastStatus` (offline only): last HTTP status, `-1` refused, `-2` timeout, `-3` malformed reply.
- Notice codes: `fallback_port`, `config_from_bak`, `config_broken`, `config_newer`, `dev_mode`,
  `signatures_invalid`, `health_failed`.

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
Fallback without EventSource or after 3 stream errors: `GET state` every 5 s with `If-None-Match`.
