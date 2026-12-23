# ps5-dash REST API `/api/v1` (contract, current main: M1–M4, ux3, ux4, recog4, life4, hwstat)

Changed only in `main`. Types: `web/src/types.ts` (UI + mock server), JSON schemas: `docs/schemas/`.
Base: `http://<console-ip>:<port>/api/v1/`, port 10000 (fallback 10001–10009 only while a foreign service holds 10000, see `server.fallback_port`; the copy moves back to 10000 by itself when it is free, the `fallback_port` notice disappears and the shortcut is rewritten).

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
| `not_implemented` | 501 | reserved for endpoints of a later milestone (none in M1–M4) |
| `busy` / `sse_busy` | 503 | no free worker / more than 6 event streams (client falls back to polling) |

## Endpoints
| Method, path | Request | Response |
|---|---|---|
| `GET state` | `If-None-Match` optional | 200 `State` + `ETag: W/"s<state rev>-c<config rev>"`, or 304 |
| `GET events` | — | SSE stream (below) |
| `GET hw` | — | 200 hardware values by groups (`docs/schemas/hw.schema.json`, see “PS5 status”) · 404 `hw_disabled` |
| `POST hw/reset` | — | 200 `{ok}`: tries sensors again that were switched off after a crash / hang · 404 `hw_disabled` |
| `GET info` | — | 200 `ServerInfo` |
| `GET settings` | — | 200 `{rev, settings}` |
| `PUT settings` | `{settings?: Partial<Settings>, rev?}` or bare `Partial<Settings>` (merged) | 200 `{rev, settings}` · 409 · 422 |
| `POST settings/reset` | — | 200 `{rev, settings}`: every setting back to its default except `port`; tiles, groups, uploads stay |
| `GET config` | — | 200 config.json document (`docs/schemas/config.schema.json`) |
| `PUT config` | full config with `rev` | 200 `{ok, rev}` · 409 · 422 · 428 |
| `GET export` | — | config.json as attachment `ps5-dash-config.json` |
| `POST import` | config document (any schema_version ≤ 2, migrated; `rev` ignored) | 200 `{ok, rev}` · 422 |
| `POST import/fs` | `{"path": "/mnt/usb0/x.json"}` — config file on the console's disks (rules of `GET fs`, ≤ 512 KB) | like `POST import` · 400 `bad_path` · 403 `outside` · 404 · 413 · 415 |
| `POST export/fs` | `{"dir": "/mnt/usb0/backup", "name": "ps5-dash-config.json"}` — name `[A-Za-z0-9._-]{1,64}` ending `.json`, no leading dot; existing whitelisted folder; written via a temp file + rename, never through a symlink | 200 `{ok, path}` · 400 `bad_path` · 403 `outside` · 404 · 415 (target is not a regular file) |
| `POST tiles` | `TileInput` (or `{tile: TileInput, rev?}`); manual: `name` + `url` required | 201 `{rev, tile}`; id `man:u<N>` (or `sig:<signatureId>`) |
| `PATCH tiles/{id}` | partial `TileInput`; any tile of `GET state`, also a found service (`sig:…`, `unk:9050`); `id` URL-encoded | 200 `{rev, tile}` · 404 · 409 `too_many_tiles` · 422. For a found service only the given fields are stored, the rest keeps following the service; the id does not change |
| `DELETE tiles/{id}` | — | 200 `{ok, rev}` · 404. A tile added by hand is deleted; for a found service the stored changes are dropped (it is shown as found again) |
| `PUT layout` | `{tiles?: [{id, order, groupId}], groups?: Group[], rev?}` | 200 `{ok, rev}` · 409 · 422. Places of any tiles (unknown ids are skipped) and, if given, the whole group list, in one save |
| `POST tiles/{id}/launch` | optional `?slot=<slot key>` (URL-encoded, from `tile.pm.slots`) | 202 `{ok, task}` — result via SSE `task`; 503 `pm_unavailable`/`pm_api_disabled`/`pm_too_old`; 409 `not_installed`/`already_running`/`busy`/`ambiguous_slot`/`pm_status_unknown`/`no_pm_id`; 400 `bad_slot`; 404 `no_such_tile` |
| `POST tiles/{id}/stop` | — | 200 `{ok, stopped, stuck, already}` · 202 `{ok, stopping: true}` when it takes longer than 2.5 s (result: SSE `task` with `action: "stop"` + tile state) — see “Stop” below · 409 `not_stoppable`/`busy`/`no_process`/`stop_unavailable`/`stop_refused` · 500 `stop_failed` · 404 |
| `GET pm/catalog` | — | 200 `{payloads: [{id, name, installed}]}` — Payload Manager's catalog (binding a tile to a payload) |
| `POST icons` | raw PNG/SVG body (≤ 256 KB, ≤ 1024×1024; SVG without script/handlers/external refs) | 201 `{ok, name: "u<N>.png", url, icon: "upload:u<N>.png"}` · 413 `body_too_large` · 415 `unsupported_type` · 422 `unsafe_svg`/`too_big_dimensions` · 409 `too_many_icons` (64) |
| `DELETE icons/{name}` | — | 200 · 400 `bad_name` · 404 |
| `POST background` | raw JPEG/PNG body (≤ 4 MB, ≤ 8192 px) | 201 `{ok, name: "b<N>.jpg", url, background: {kind: "upload", value}}` · 413 · 415 · 422 · 409 `too_many_backgrounds` (12) |
| `POST background/import` | `{"path": "/mnt/usb0/x.jpg"}` — picture on the console (see `GET fs`) | 201 like `POST background` · 400 `bad_path` · 403 `outside` · 404 · 413 · 415 · 409 |
| `POST icons/import` | `{"path": "/mnt/usb0/x.png"}` — PNG on the console as an own icon | 201 like `POST icons` · 400 · 403 · 404 · 413 · 415 · 422 · 409 |
| `GET fs` · `GET fs?path=<abs>[&kind=picture\|json]` | — | console file picker (backgrounds, icons, config import/export): `{roots:[{path}]}` (existing ones of /data, /mnt/usb0–7, /mnt/ext0–7) or `{path, parent, entries:[{name, dir}\|{name, size}], truncated}` (folders + *.jpg/jpeg/png, or *.json with `kind=json`; no hidden names, ≤ 400; symlinks leading out of the root are hidden) · 400 `bad_path` · 403 `outside` · 404 |
| `GET fs/file?path=<abs>` | — | the picture (JPEG/PNG ≤ 4 MB, `Cache-Control: no-store`) for the preview · 400/403/404/413/415 |
| `DELETE backgrounds/{name}` | — | 200 (if it was the current background, settings fall back to the default colour) · 400 `bad_name` · 404 |
| `GET diag` | — | attachment `ps5-dash-diag.json`: server, notices, tile count, SSE clients, `lifecycle` (last 32 events `{at, tile, event, text}`), log tail |
| `POST scan` | `{mode: "quick"\|"full"}` (empty body = quick) | 202 `{ok, started, mode, scan: Scan}`; `started: false` = a scan is already running · 422 bad mode. Progress/result in SSE `scan` |
| `GET shortcut` | — | 200 `Shortcut` |
| `POST shortcut` | `{action: "reinstall"\|"remove"}` | 202 `Shortcut` (work runs in its own thread; result in the next `GET shortcut`/`state`) · 422 |
| `POST shutdown` | — | 202; used by a newer copy to take the port over (single instance). A newer copy also finds older ones by process name (`ps5-dash.elf` / `ps5-dash-probe.elf`) and sends SIGTERM (same graceful quit), SIGKILL after 3 s |
| `GET /`, `/index.html`, `/assets/*` | — | embedded UI: gzip if `Accept-Encoding: gzip`, `ETag` + 304; HTML `no-cache`, `app-<hash>.*` immutable 1 year. Dev: files in `/data/ps5-dash/www/` override (notice `dev_mode`) |
| `GET /bg/p/<name>.svg` · `/bg/u/b<N>.jpg\|png` · `/icon/u<N>.png\|svg` · `/icon/pm/<key>.png\|jpg\|svg` | — | (`/icon/pm/`: Payload Manager icons from the cache, immutable) built-in patterns, uploaded/imported backgrounds and icons (embedded), patterns (embedded), uploads; `ETag`/304; SVG with `Content-Security-Policy: default-src 'none'; sandbox` and `nosniff`. Names are validated strictly (no paths) |

Body limits: 64 KB by default, `POST icons` 256 KB, `POST background` 4 MB, `POST import`/`PUT config` 1 MB
(larger `Content-Length` → 413 before the body is read). Uploads are the raw file; the type is taken from the
content (magic bytes / SVG root), never from the name; stored names are generated by the server.

## Payload Manager (M4, ux3)
ps5-dash talks to PM at `http://<console LAN IP>:8084/` (owner rule: the interface address; `host_ip` in `server`),
with `X-PLDMGR-Request: 1`, `Host: <ip>:8084` and no Origin — the browser cannot (PM rejects foreign Origin).
`GET /api/v1/info` at start, every 10 min while PM is usable and every 30 s while it is missing / API off (there is no
manual refresh any more); `GET /api/v1/status?id=` for every pm_id of the tiles (cache; also after each config
change). Catalog and icons come from PM's own UI routes (not part of its Payload API): `GET /repository_payloads`
(ids, names, `icon_key`, source; for `GET pm/catalog`) and `GET /repository_icons?source=<id>` (`{icons: {key:
data-URI}}`, ≤ 12 KB each). The icon of every watched pm_id is decoded, checked by content (PNG/JPEG, SVG without
script/handlers/external refs) and cached as `<data>/cache/icons/<icon_key>.<ext>` (files no tile refers to are
deleted); the tile gets `pm_icon: "/icon/pm/<file>"`. No update checking at all (owner, ux3).
Buttons (`tile.actions`, decided by the server): `launch` = API usable && installed && tile **not online** (hidden
while it runs, starts or stops; without a check: for 20 s after a launch). Timeouts: launch 30 s, status 20 s.
`state.pldmgr`: `{checked, available, error, tasks: [{id, tile, action}]}`; `error` = `pm_unavailable` (no answer on 8084),
`pm_api_disabled` (UI: "turn on the API"), `pm_too_old` (api < 1). The UI shows one line in "About".
`tile.pm`: `{id, known, installed, error, task, slots: [{slot, kind}]}`.

### Launch: `starting` → `online` | `failed`
An accepted launch puts the tile into `starting`: checked every second, `online` at the first answer. The limit is 60 s
after Payload Manager confirmed the start (its `launch` returns before the payload has opened its port; its `status`
only says `installed`, never "running"). Then `failed` with `stateReason`; the check goes on every
`health_interval_s`, so a slower service still turns `online`. `pm_timeout`/`pm_bad_reply` do not end `starting`.
The same happens without a launch from here when the process of an offline tile appears (`match.process`, process list
every 3 s), except that it falls back to `offline`, not `failed`. A launch during `starting`/`stopping` = 409 `busy`.

### Stop (`POST tiles/{id}/stop`)
PM's Payload API has no stop ("Payload Manager never stops running payloads"), so ps5-dash ends the process itself
(`src/core/pstop.c`, jobs in `life.c`): running processes from sysctl `KERN_PROC` are matched against the signature's
`match.process` (anchored `^…`, case-insensitive). Any tile, from the config or found, whose signature has
`match.process`; `actions.stop` = online, starting or its process is alive. Never: our own pid, pid ≤ 1, names starting
with `sce`, `mini-syscore`, `kernel`, `init`, `ps5-dash`, `pldmgr`, `elfldr`, `kstuff`; more than 4 running matches =
`stop_refused`. SIGTERM, up to 10 s (Transmission saves its state), SIGKILL, up to 3 s, then the process list and the
port are checked, and once more if something restarted it. Processes in state 4 that SIGCONT does not wake are leftovers
stuck in `exit()`: not running, counted in `stuck`, never a failure. Nothing running = 200 `already: true`. `no_process`:
the port answers but no process has the known name. Host builds: `PS5DASH_TEST_PROCS` / `PS5DASH_TEST_PROCS_FILE`.

Task errors (`code` in SSE `task`) are PM's own codes (`busy`, `ambiguous_slot`, `not_installed`, `not_in_catalog`,
`local_slot`, `source_removed`, `not_allowed`, `launch_failed`, `internal_error`, `bad_request`,
`forbidden`, `api_disabled`, `not_found`) or `pm_timeout`/`pm_unavailable`/`pm_bad_reply`; the UI has a text for each.

## PS5 status (`GET hw`, SSE `hw`)
`{schema: 1, groups: {temps, cooling, power, clocks, cpu, memory, storage, game, system}}`; every group has `status`:
`ok` / `stale` (+ `age_ms` and values), `pending` (not measured yet), `unavailable` (+ `reason`: `missing` / `error` /
`range` / `skipped` / `hung`). °C, W, MHz, %, bytes, seconds; a missing field inside a working group is `null`;
`game.title_id: null` = no game running. The answer is the last snapshot; sensors are read (fans, power, clocks, CPU
every 3 s, SoC sensors 6 s, memory/game 12 s, disks 60 s) only within 10 s after a `GET hw` or while a stream
`GET events?hw=1` is open. That stream gets `hw` events: first the whole document, then only groups that changed
(replace the group as a whole; `groups: {}` = nothing changed). Streams without `hw=1` never get them. Setting
`hw_enabled` (default true) switches all of it off. No serial numbers, addresses, disk names or other identifiers.
Details, thresholds, protection: `docs/HW-STATUS-SPEC.md`. Host builds answer with mock values.

## State (`GET state`)
```json
{ "etag": "W/\"s12-c3\"", "config_rev": 3,
  "server": { "app": "ps5-dash", "version": "…", "platform": "ps5", "port": 10000, "base_port": 10000,
              "fallback_port": false, "took_over": false, "uptime": 42, "dev_mode": false,
              "config_readonly": false, "signatures": 73, "host_ip": "192.168.1.50", "network": true },
  "settings": { …config.settings… }, "groups": [],
  "tiles": [ { "id": "man:u1", "name": {"en": "NAS", "ru": "NAS"}, "icon": null, "url": "http://{host}:8080/",
               "state": "online", "lastStatus": null, "pm_icon": null, "kind": "manual", "edited": false,
               "signatureId": null, "check": {"type": "http", "port": 8080, "path": "/", "expect": []},
               "hidden": false, "order": 0, "groupId": null,
               "pm_id": null, "pm": null,
               "actions": {"open": true, "launch": false, "stop": false, "hide": false, "delete": true} } ],
  "scan": { "available": true, "status": "idle", "mode": "quick", "done": 68, "total": 68, "found": 3, "new": 1,
            "lastAt": 1797731457, "lastMs": 420, "intervalS": 60, "services": 3, "processes": true,
            "hostIp": "192.168.1.50", "network": true },
  "shortcut": { "titleId": "DASH10000", "state": "installed", "present": true, "port": 10000, "ip": "192.168.1.50",
                "deeplink": "http://192.168.1.50:10000/", "error": null, "hung": false, "at": 1797731457 },
  "pldmgr": {"checked": true, "available": true, "error": null, "tasks": []},
  "media": {"patterns": [{"name": "hex", "url": "/bg/p/hex.svg", "w": 56, "h": 56}], "backgrounds": [], "icons": [],
            "limits": {"icon_bytes": 262144, "background_bytes": 4194304, "icons": 64, "backgrounds": 12}},
  "notices": [ {"code": "fallback_port", "detail": "port 10000 is busy, using 10001"} ] }
```
- `host_ip`/`network`: the console interface address (see "Addresses" below); `network: false` = no interface, loopback
  fallback, the UI shows "no network".
- `server.repo`: project page for the footer (build constant `REPO_URL`, Makefile).
- **One model for all tiles** (ux4, there is no "pin"): `kind` is `manual` (added by hand, id `man:u<N>`), `service`
  (recognised, id `sig:<signatureId>`) or `unknown` (an open port no signature fits, id `unk:<port>`, `name: null`; the
  client shows "Service :port"; also another ps5-dash copy, `self:<port>`). An unknown service the user named or put into a group
  becomes `service`. Every tile has the Payload Manager icon, launch and stop as soon as its payload is known.
- config.json keeps for a found service only what the user changed (`edited`), its place and `hidden`; an entry with
  only a place is not shown while the service is not there. A tile added by hand that points at `{host}` and the port
  of a recognised service gets its `signatureId` at run time.
- `discovery` `{port, kind, inactive, present, title, guess}` (+ `"system": true` for a service of the console itself,
  e.g. Remote Play :9295; such tiles are `kind: unknown`; `name` of an unknown one = the best name found in the reply -
  page title, `X-App-Name`, auth realm, JSON `name`, metrics, `Server`, FTP/SSH banner - else "Maybe X (:port)" when only
  the port fits signature `guess`) is present while the scanner knows the service; `inactive`: no
  edits and not seen for 24 h (the UI shows it only if it can be launched); forgotten after 7 days.
- One tile per port (recog5): a service with several ports gets a tile for each. The signature's first port is
  `sig:<id>`, every further port `sig:<id>:<port>` (e.g. Transmission: `sig:transmission` = web UI :9091, process
  `transmission_d.elf`; `sig:transmission:9092` = settings page, process `Transmission.elf`, name
  "Transmission — Settings"). Each port has its own health check, `pm_id`, and its own process for stop/status
  (signature `ports[].process` / `ports[].pm_id` / `ports[].name`, else the signature's). There is no `links` field
  any more.
- A hand-made tile (`man:*`) on a recognised port takes the signature's name, icon and `pm_id` while its name is a
  placeholder ("Service :<port>", "Maybe X (:<port>)", the unknown page title); a found tile whose port is already
  covered by a stored tile is not listed twice.
- `server.signatures`: exact number of signatures loaded (all confidence levels). It is a diagnostic number, not the
  number of services that can be recognised without doubt.
- `scan.status`: `idle` | `running`.
- `shortcut.state`: `idle` | `running` | `installed` | `unchanged` | `removed` | `failed` | `timeout`; `hung: true` = an
  AppInstUtil call never returned, no further attempts until restart.
- `state`: `checking` (new/changed check, not yet run) · `online` · `offline` · `unknown` (check `none`) · `starting` ·
  `stopping` · `failed` (a launch from here did not lead to an answer; cleared by a launch, a refresh or an answer).
- `stateReason` (`failed` only, else null): `no_answer` (process runs, port does not answer) · `no_process` (never
  appeared) · `exited` (appeared and ended) · `port_busy` (the port accepts but nobody answers, e.g. a leftover of the
  old copy) · `timeout` (process name not known) · or a Payload Manager task code (`launch_failed`, …).
- `lastStatus` (offline only): last HTTP status, `-1` refused, `-2` timeout.
- `actions`: what is possible now: `open`, `launch` / `stop` (see "Payload Manager"), `hide` (found services: `PATCH
  {hidden: true}`; `hidden: false` brings it back) or `delete` (tiles added by hand). Every tile can be edited.
- `TileInput.icon`: `"pm"` (Payload Manager icon), `"glyph:<name>"`, `"upload:<file>"` or `null` = automatic
  (`settings.icon_source`: `pm` (default) = the payload's PM icon when the server has one, else a glyph; `builtin`).
- Notice codes: `fallback_port`, `config_from_bak`, `config_broken`, `config_newer`, `dev_mode`,
  `signatures_invalid`, `health_failed`, `pldmgr_failed`.
- Settings added in M4: `background.blur` (0–20 px), `tile_alpha` (40–100 %); `background.value` is validated per kind.
- Config schema 2 (ui-fixes-2): `background.scale` (patterns, 50–300 %, step 10 in the UI, default 100) and
  `header_color` (`"auto"` or `#rrggbb`, default `auto`). Built-in photos were removed: background kind `builtin`
  (schema 1, old UIs, imports) is accepted and turned into the default pattern `dots`; `/bg/b/*` is gone.
  `/data/ps5-dash/bg/` (photos written by M4 builds) is no longer read and may be deleted.
- ux4 (still schema 2): `tiles[].pinned` and `settings.show_unknown` of older files are ignored and no longer written;
  `tiles[].check: null` = automatic.
- ux3 (still schema 2, read leniently): `settings.icon_source` (`pm`|`builtin`, default `pm`); check type `tcp` removed
  (read as `http`, written back as `http` on the next save).

## Addresses (owner requirement 2026-12-20)
Every local connection - health, scan, probe, Payload Manager client - goes to the console **interface address**
(`src/core/netif.c`: an UP non-loopback non-link-local IPv4, wired before wireless; re-read every 10 s, so a new
address after rest mode is picked up), never to 127.0.0.1: services may listen on the interface only. Loopback is
used only when no interface exists. Tile links: the UI replaces `{host}` with the page's host, or with
`server.host_ip` when the page itself was opened via loopback. The home-screen deeplink is
`http://<interface ip>:<port>/` and is rewritten when the address or the port changes.

## Discovery (M2, recog4; history: docs/archive/PLAN.md §3)
- Level A: process names (`sysctl KERN_PROC`) every 5 s - adds one match point when `match.process` fits.
- Level A' (listening ports per process, `KERN_PROC_FILEDESC`) was removed: on PS5 12.60 it failed for 99 of 101
  processes and `net.inet.tcp.pcblist` returned ENOENT (`docs/probe-12.60.json`). Only the probe keeps the spike.
- Level B: quick scan of the ports of all signatures + manual tiles + `scan.extra_ports` + earlier found ports, minus
  `scan.exclude_ports` and our own port: non-blocking connect, 32 at once, 250 ms; at start, every
  `scan_interval_s` and on `POST scan`. Full scan 1–65535 only on `POST scan {mode:"full"}`: 64 at once, 20 ms pause
  per 1024 ports, progress in SSE `scan` (at most every 0.4 s).
- Level C: quiet ports (9020, 9021, 3232, 9081, 9090, 47991 and signatures with `quiet: true`) get a connect only -
  nothing is sent or read. Others: 300 ms banner wait without sending (FTP `220`, telnet), else one
  `GET <path> HTTP/1.0` (paths: `/` plus `match.http.path` of signatures listing the port), ≤ 32 KB within 1.5 s.
- Never connected to, by scan, probe or health check: **9049**, the stop port of LiveShell (a bare connection stops it).
- Recognition (`src/core/svcprobe.c`): **a port number alone never identifies a service.**
  - *recognised* = a listed port + evidence, where evidence is one of: a page title in `match.titles` (regexes), an explicit
    `match.http` condition (`headers`, `title`, `server`, `body`), `match.banner`, or a running process
    (`match.process`). Without a listed port: a title with `match.title_strong` (it names the app), a banner with
    `match.banner_strong`, `match.http.strong`, or two explicit http conditions. Quiet signatures: the open port.
  - *maybe* = listed port + plausible reply, no evidence -> an unknown tile with `guess`.
  - A page title that fits none of the signature's titles (and no process) rules the signature out, as does an explicit
    http condition that fails. More points win, then `verified`/`confidence`; a tie = no match.
  - `ports[0]` is the main port; for the others only port, titles and process count, not `match.http`.
  - Nothing matched and the start page has no name: `/api`, `/metrics`, `/status`, `/health` are asked once (not on every
    scan; not after 401/403).
  Regex dialect (`src/core/minire.c`): literals, `.`, classes, `\d \w \s`, `* + ?`, `^ $`, case-insensitive.

## Health checks
On the console interface address, one type `http` (or `none` = off; `tcp` in old configs/imports is read as `http`):
connect, `GET path`, only the status line is read. Refused / connect timeout → failed. A valid HTTP status line →
ok if in `expect`, or any status < 500 if `expect` is empty. Accepted but no HTTP answer (FTP banner, TLS, binary,
silence until the timeout, close/reset) → ok with status 0: the service is alive. Timeout 1.5 s. Online tiles every
`health_interval_s` (5 s), offline ones every 10 s (and at once when a scan sees their port open), 4 checks in parallel. Hysteresis: a failed check of an online tile is retried after
1 s; the second failure in a row makes it offline (a stopped service is offline after ≤ interval + ~2.5 s).
No hysteresis while `starting`/`stopping` and after `POST scan`, which re-checks every tile at once, even if a scan is
already running. After a stop and during a start a service known to speak HTTP must really answer: status 0 is not ok.

## SSE (`GET events`)
`retry: 3000`, then events (one-line JSON data), heartbeat comment `: ping` every 15 s:
- `hello` `{etag}` — on connect; the client reloads `state` if its etag differs.
- `state` `{etag, tiles: [Tile]}` — tiles whose status changed (replace by id).
- `config` `{config_rev}` — configuration changed: reload `state`.
- `resync` `{}` — the client fell more than 64 events behind: reload `state`.
- `scan` `Scan` — scan started / progress / finished (same object as `state.scan`).
- `resync` `{reason: "discovery"|"netif"}` — found services or the interface address changed: reload `state`.
- `hw` `{schema, groups}` — hardware values, only on streams opened with `?hw=1` (see “PS5 status”).
- `toast` `{code}` — reserved.
- `task` `{id, tile, pm_id, action: launch|stop, status: running|done|error, elapsed_s, code}` — a stop only when the request was answered with 202 (no `pm_id`); Payload Manager task: `running` at start and about every 2 s, then `done`/`error`.
- `pldmgr` `{}` — PM status/cache changed: reload `state`. `media` `{}` — uploads changed: reload `state`.
Fallback without EventSource or after 3 stream errors: `GET state` every 5 s with `If-None-Match`.
