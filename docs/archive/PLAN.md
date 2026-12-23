# ps5-dash — work plan

Status: v3 (2026-12-19) — merge of two independent plans: `docs/archive/PLAN-opus-v2.md` (Opus) and
`docs/archive/PLAN-glm54.md` (GLM 5.4). Priority: `docs/DECISIONS.md` > this plan > archive.
Target firmware **12.60**, port **10000**, license **GPL-3.0-or-later**, languages ru + en. No code yet.

## 1. Summary, goals, non-goals

A single ELF for a jailbroken PS5: a built-in HTTP server on :10000 serves a dashboard — a grid of tiles for the console's **network
services** (web UIs and TCP services of other payloads) with a link, an icon and an online/offline indicator.
ps5-dash is **not a Payload Manager**: apps without a network service are not shown and there are no "launch-only" lists.

Principle: **thick server, thin client.** Scanning, probes, health checks and Payload Manager calls are done by the server
in C; the browser talks only to its own origin and receives ready-made state (the tile's `actions` are computed by the server).

Goals for v1 (0.1.0):
1. Open `http://<ip>:10000` or a home-screen shortcut — what is running is visible at once.
2. Auto-discovery: processes + scan of known ports + probe by signatures; manual tiles.
3. "Launch" (only offline and installed in PM) and "Update" buttons via the Payload Manager API.
4. PS5 browser (D-pad, 1080p/4K), phone, PC; ru + en with a mechanism for new languages.
5. Customization: theme, accent, background (built-in pictures/patterns + custom), size, groups, order, icons.
6. A signature database from the stores — a reproducible pipeline with evidence for every entry.

Non-goals for v1: stopping processes; launching ELFs bypassing PM (via elfldr :9021); proxying to services; PIN/HTTPS;
LAN devices/mDNS; own installer from the stores; regular full scan 1–65535 (on command only);
kernel hacks.

## 2. What we reuse (verified against the sources 2026-12-19)

| What | From | How |
|---|---|---|
| Docker build | `~/ps5work/leonida-enhanced-edition/build/{Dockerfile,build.sh}` | Base; raise SDK to **v0.50** (Leonida has v0.42), pin version + sha256; before building run `gh api repos/ps5-payload-dev/sdk/releases/latest` |
| Import check | `Transmission-PS5/scripts/check-imports.sh`, `allowed-imports.txt` | Mandatory: an extra NEEDED = loader refusal/hang |
| incbin of static files | `Transmission-PS5/src/asm/` | gzip assets in the ELF |
| HTTP server | `leonida…/src/webui_server.h` (skeleton), SSE — `ps5-payload-manager/src/http_server.c` | Own mini-server on `poll`/threads, SSE modelled on PM |
| Processes | `Transmission-PS5/src/manager/procinfo.c`, `ps5-payload-manager/src/process_mgr.c` (`sysctl KERN_PROC`) | Discovery level A; works on the console |
| `KERN_PROC_FILEDESC` | `procinfo.c:272`, `PS5HomeScreenManager/src/platform_ps5.c:242` | Works on PS5 (for files); sockets (`kf_sock_*`, port) — **not verified** → spike S2 |
| Payload API | `ps5-payload-manager/PAYLOAD_API.md`, `src/http_server.c` | info/status/update/launch on 8084 (§3.5) |
| Shortcut | `leonida…/src/webui_shortcut.h` (in-process, `kernel_dynlib_resolve` by NID `Wudg3Xe3heE`), `Transmission-PS5/src/icon-helper/` (separate helper, libSceIpmi→libSceAppInstUtil) | §4.5 |
| WebKit/input facts | `Transmission-PS5/CLAUDE.md` §5, §8 | D-pad=Arrow*, Square=F2; own dialogs instead of alert/select |
| Polyfills, build target | `ps5-payload-manager/frontend/{src/polyfills.js,vite.config.js}` | target safari11 — confirmed to work on the console |
| UI mock server | `ps5-payload-manager/frontend/mock-server.js` | Front end without a console |
| Host tests | `Transmission-PS5/src/icon-helper` (`PS5TM_HOST_TEST`) | POSIX core builds on the host |
| i18n checker | `Transmission-PS5/locales`, `tools/` | Completeness/unused keys |
| Catalog format | `payloads.json`/`icons.json` (Transmission, HSM, PM `CUSTOM_REPOSITORIES.md`) | Source of `pm_id`; ps5-dash publication; PNG ~128², no WebP |

Licenses: Transmission-PS5, HSM, Payload Manager — GPL-3.0; when copying code check LICENSE and add an
origin header; `THIRD_PARTY_NOTICES.md`, assets — `CREDITS.md`.

## 3. Service discovery

Three layers are merged by the server into one registry. Field priority: **manual > discovered > signature**.
- `signatures.json` (in the ELF) + `signatures.local.json` (user) — what a service is and how to recognize it.
- discovered (memory + `/data/ps5-dash/state.json`) — what is found right now.
- `config.json` — user edits, order, hidden, manual tiles.
An auto tile appears when a signature matches; a "pinned" one stays even offline; an unpinned one that vanished
moves after 24 h to the collapsed "Inactive" group.

### 3.1 Level A — processes (cheap, every ~5 s)
`sysctl KERN_PROC` → `ki_comm`/path; `match.process` in the signature (regex). A match = "process exists", port from the
signature, wait for confirmation from level C. The name is often `payload.elf` → silent, B/C do the work. Enrichment only.

### 3.2 Level A' — port by process — **REJECTED in practice (S2 FAIL on 12.60)**
Verified on the console (`docs/probe-12.60.json`): `KERN_PROC_FILEDESC` returned an error for 99 of 101 processes, no sockets
(S2a FAIL); `net.inet.tcp.pcblist` — errno 2 (S2b FAIL). The `discovery-filedesc` option was removed from the main code
(fix-shortcut-lock); the spike remains only in the probe as a recorded negative result. Ports — only B.
S1 (process list) works: the names `Transmission.elf`, `transmission_d.elf`, `leonida-webui`, `HomeScreenManager`,
`pldmgr.elf`, `web-file-mgr.elf`, `elfldr.elf` were added to the signatures' `match.process` (+1 to the score, not a separate feature).

### 3.3 Level B — scan of known ports
- Only the console itself, at the **address of its network interface** (`src/core/netif.c`, getifaddrs; owner requirement 2026-12-20:
  a service may listen only on the interface, not on 0.0.0.0, loopback gives false offline). 127.0.0.1 is only an emergency
  fallback without a network (UI: "no network"). We do not scan other LAN devices.
- List = `ports[]` of all signatures + ports of manual tiles + `extra_ports`; without 10000 (that is us).
- Non-blocking `connect()`+`poll`, parallelism 16–32, timeout 250 ms, connect → close immediately.
- Quick: at start, every 60 s, on button (<1–3 s). Full 1–65535: on command only, with progress and
  confirmation, 64 in parallel (~10–60 s), without sending data to unknown ports except the HTTP probe.
- **Quiet ports** (connect without data, never probed): 9020/9021 elfldr (otherwise we would "load" garbage as an ELF),
  3232 klog, 9081, 9090, 47991 and anything a signature marks `quiet: true`.

### 3.4 Level C — probe (identification + health)
- HTTP: `GET <probe.path> HTTP/1.0`, timeout 1–2 s, read ≤32 KB: status, `Server`, `WWW-Authenticate`,
  `<title>`, body substring/regex, a second path/JSON key if needed.
- Non-HTTP: banner 300 ms without sending (FTP "220", telnet). Such tiles are visible (it is a network service), the link is `ftp://`
  or a hint "opens in a client".
- (RECOG4, 2026-12-22: a port alone does not identify — a title/header/banner/process is required, port only = "possible"; exact rules in `docs/API.md`, Discovery.) Conflict — the one with more matches wins; otherwise "Unknown service
  :port" (hidden by default via the `show_unknown` setting) with a "This is …" button.
- Health is done by the **server** (the browser cannot: different ports = different origins, no-cors is opaque): 5 s for
  visible/pinned, 30 s for the rest; hysteresis: offline after 2 failures, online after 1 success;
  `rttMs` — median of 5 measurements; version — `match.version` regex or from PM.

### 3.5 Payload Manager (buttons, decision 4)
Verified in `ps5-payload-manager/src/http_server.c:100-110,520`: mutations are rejected on `Sec-Fetch-Site:
cross-site`, on a foreign `Origin`/`Referer`; without them `X-PLDMGR-Request: 1` is required. So from the browser page at :10000
PM is **unreachable**; our server sends a request without Origin + the marker → it passes. Chain: UI → `POST /api/v1/tiles/{id}/
{launch|update}` → ps5-dash → `<interface IP>:8084`.
- `GET /api/v1/info` at start and every 10 min: whether PM exists, `api ≥ 1`, `enabled` (disabled → buttons hidden,
  hint "enable the API in PM").
- `GET /api/v1/status?id=<pm_id>` for all `pm_id` from signatures/manual bindings, without `refresh` (cache); `refresh=1`
  only on the "Check for updates" button (PM limit 2 min).
- `POST update` — "Update" when `update_available && updatable`; separate thread, timeout ≥120 s, progress via SSE.
- `POST launch` — "Launch" **only** when offline + installed; hidden for online (decision). `ambiguous_slot` →
  slot choice. `ok:false` errors → toast by the i18n key of the code.
- Unofficial PM endpoints (`/processes_list`…) are not used. Foreign directories (`/data/pldmgr/`) are not read.
- No PM / API disabled → everything except the buttons works. PM cannot list "all installed" — only by id.

### 3.6 Manual mode
Add/edit: name, URL or port, icon (built-in/PNG/SVG upload ≤256 KB), probe (auto/none/custom),
group, `pm_id`. For signature tiles — only an `override` with "Reset". Hide/restore, pin, export/import.

### 3.7 Signature pipeline from the stores (M3a, host/CI, not the console)
`tools/catalog-scan/` (Node, no dependencies except `gh`), a separate worktree. Details — `docs/DECISIONS.md`.
- **Source adapters** `sources/*.mjs`, interface `list() → [{titleid,name,kind,category,description,version,
  source_repo,artifact_url,sha256,icon_url}]`: ProsperoStore (`darkxex/ps5-homebrew-catalog`, ~309 `apps/<TITLEID>.json`
  + `prosperostore.net/api/v1/index.json`), PM `payloads.json` (provides `pm_id`), other stores found by the agent;
  local `~/ps5work/*` — supplementary.
- **A Ingest**: normalization, dedup by `source_repo`/titleid, pre-filter "has a network service"; the rest is discarded.
- **B no LLM, sources first**: README, tree, topics; clone at the version tag into `$TMPDIR/catalog-scan/<titleid>/`
  (new empty directory for writing, no execution). Artifact (sha256, `strings`) — only if there are no sources,
  confidence ≤ medium. Rules: `bind|listen|htons\(|#define \w*PORT|:\d{4,5}|http://`, "port" in the README.
  → `evidence.jsonl` `{titleid,version,port,proto,file:line,snippet,rule,confidence}`; README+code = high.
- **C LLM only for ambiguous cases**: shards of 15–20, cheap models in parallel (collect + `outputSchema`, input is
  only a slice of the evidence), one consolidation pass.
- **D** cache `titleid+version+sha256` in `.cache/` (gitignore); a single `github-pat`/`gh` token, ≤1 req/s, backoff 403/429/5xx, ETag.
- **E** `docs/signatures-review.md` — low/medium for the owner to check on 12.60 → `verified: true`.
- Output (committed): `signatures.src.json` (with evidence) → built into a compact `signatures.json` for the ELF
  (without evidence; with RECOG4 `low` is included too) + `docs/signatures-sources.md`. The initial 15–20 signatures (table below) are entered
  manually in M2 so as not to wait for the pipeline. Host test: each signature against a saved mock response.
- Estimate: 40–70 network apps out of ~309; A+B ~1.5–2.5 thousand GitHub requests, 30–60 min for the first run; C ≲300 thousand tokens.

Already confirmed from sources/README:

| Service | Port | Type | Source |
|---|---|---|---|
| elfldr | 9021 (9020 old) | **quiet**, no data | README shsrv/ftpsrv/etaHEN, `Transmission-PS5/src/manager/launch.c` |
| Payload Manager | 8084 | HTTP + API | `ps5-payload-manager/src/main.c:135` |
| Transmission | 9091 (+9092) | HTTP | `Transmission-PS5/src/common/ps5tm_common.h` |
| Leonida EE | 1986 (lock 47991 quiet) | HTTP | `leonida…/src/webui_server.h` |
| HomeScreenManager | 9797 | HTTP | `PS5HomeScreenManager/src/main.c` |
| websrv / ftpsrv / shsrv | 8080 / 2121 / 2323 | HTTP / FTP / telnet | README ps5-payload-dev |
| klogsrv | 3232 | quiet stream | README ps5-payload-dev/klogsrv |
| etaHEN | 9081 klog, 1337 FTP, 9090, 12800 WebUI, 8000 | various | README etaHEN |

## 4. Architecture

### 4.1 Composition
A single ELF `ps5-dash.elf`, C11, SDK v0.50, no external libraries. The POSIX core `src/core/` also builds on the host
(tests), the platform part is behind `platform.h` (PS5/HOST). Single-instance: each copy sets the process name
`ps5-dash.elf`/`ps5-dash-probe.elf` (`SYS_thr_set_name`, like Transmission/Leonida/PM; otherwise elfldr gives `payload.elf`);
a new copy finds the earlier ones by exact name (sysctl KERN_PROC, S1) → SIGCONT+SIGTERM (soft exit) → SIGKILL after 3 s,
plus `POST /api/v1/shutdown` if the port answers as ps5-dash; waits for the port up to 8 s and takes the SAME port. Fallback
10001–10009 — only if the port is held by a foreign service; when it is freed, the copy returns by itself and rewrites the shortcut.
(12.60: old copies without a name hung in STOP state, did not answer HTTP → status -2 → copies piled up on 10001+.)

```
src/main.c          start: lock, config, threads, shortcut (asynchronous)
src/core/http.c     mini-server: listen, up to 8 workers, request limits, gzip static files, ETag
src/core/api.c      REST, CSRF check of mutations   src/core/sse.c   /events
src/core/config.c   config.json: migrations, tmp+rename+fsync, .bak
src/core/registry.c merging layers → tiles + actions
src/core/{proclist,scan,probe,health,pldmgr,json,log}.c
src/ps5/shortcut.c  shortcut (§4.5)   src/ps5/sysinfo.c  FW, IP, console language (dlsym, opt.)
web/                front end (§5) → web/dist → incbin
```

### 4.2 Threads
http (workers) · scanner (A every 5 s, B every 60 s) · health (5/30 s) · pldmgr (start + 10 min, update in
a separate task) · shortcut (once at start) · monitor (10 s: stuck tasks, log rotation, after rest mode —
rescan and reconnect). No blocking operation without a timeout; http does not wait for the network.

### 4.3 REST API `/api/v1` (contract — `docs/API.md`, changed only in main)
| Method/path | Purpose |
|---|---|
| `GET state` | everything in one document: tiles (state, rtt, version, actions), scan, pldmgr, settings; ETag |
| `GET events` | SSE: `state` (patch by tiles), `scan`, `toast` (code, text on the client); fallback polling `state` 5 s |
| `GET info` | version, FW, IP, uptime, port |
| `POST scan` `{mode: quick|full}` | 202 + progress in SSE |
| `GET/PUT settings` · `GET/PUT config` (with `rev`) | settings/whole config, server-side validation |
| `POST tiles` · `PATCH/DELETE tiles/{id}` | manual tiles and override |
| `POST tiles/{id}/{launch|update}` · `POST pm/refresh` | via PM; 503 + code if unavailable |
| `POST icons` · `POST background` · `DELETE backgrounds/{name}` | uploads (PNG/SVG ≤256 KB; JPEG/PNG ≤4 MB) |
| `GET export` · `POST import` | config.json backup |
| `GET/POST shortcut` | state / reinstall / delete |
| `GET diag` | single-file report (version, threads, scan, log tail) |
| `GET /`, `/assets/*`, `/bg/*`, `/icon/*` | static files from the ELF; dev: from `/data/ps5-dash/www` if present |

Mutations: Origin/Referer = Host, otherwise `X-PS5Dash-Request: 1` (CSRF protection as in PM, not authentication; no PIN
needed). Access from the LAN is allowed — a phone must work.

### 4.4 Files on the console
`/data/ps5-dash/{config.json,config.json.bak,state.json,signatures.local.json}`, `icons/`, `backgrounds/`,
`log/ps5-dash.log` (ring 1 MB × 3). Port 10000, if busy — the first free one of 10001–10009 + a notification and
shown in the UI (the shortcut is rewritten to the actual port).

### 4.5 Home-screen shortcut (v1, created on every start — decision)
`/user/app/<TITLEID>/sce_sys/{param.json,icon0.png}` (512×512, temporary icon), `deeplinkUri =
http://<interface IP>:<port>/` (owner requirement 2026-12-20; rewritten when IP/port changes; both working projects use 127.0.0.1 — we do not) (`leonida…/webui_shortcut.h:34`, `Transmission-PS5/src/manager/icon.cc:59`,
`applicationCategoryType 65536`). Registration `sceAppInstUtilAppInstallTitleDir` (NID `Wudg3Xe3heE`); **on 12.60 this NID is absent from
libSceAppInstUtil** (S6: `resolve_title_dir`) → as in Payload Manager (`app_installer.c:74-90`), Leonida and the Transmission helper:
`sceAppInstUtilAppInstallAll` (by name via dlsym at runtime), removal `sceAppInstUtilAppUnInstall`. Idempotence: param.json matches and the marker exists → do nothing.
- Main path — **in-process, like Leonida**: resolve through `kernel_dynlib_resolve` at runtime, without a NEEDED import
  (lesson from the Leonida 1.3.0 bisection), in a separate thread with a timeout so that a hang does not affect HTTP.
- Fallback — a **helper process like Transmission** (libSceIpmi before libSceAppInstUtil, otherwise the system hangs),
  if spike S6 shows hangs. **Decision on S6 (2026-12-20): in-process** — library loading and init went through without
  hangs (rc 0), the failure was only the missing NID; the thread timeout was raised to 45 s (AppInstallAll registers all folders).
- TITLEID: format 4 letters + 5 digits; candidate `DASH10000` (recalls the port), before fixing it check for collisions
  across all connected stores and with HSM `PPSA97979`/Leonida/Transmission — done by the M3a pipeline.

### 4.6 Static files
`web/dist` (index.html + app.js + app.css) gzip → incbin; HTML `no-cache`, hashed assets — long cache.
Budget: code ≤60 KB gz; ELF ≤ ~0.6 MB (after removing built-in photos — ~0.48 MB: only SVG patterns ≤8 KB each); own pictures — as files in `/data/ps5-dash/backgrounds` (upload or choose on the console's disks).
on first start. `dist/` is not committed, it is built in Docker.

## 5. Front end

### 5.1 Stack: TypeScript + esbuild, no framework
- **TypeScript, built by esbuild** (`--target=safari11`, `--bundle --minify`), a single bundle; `tsc --noEmit` only
  for type checking in tests. Not Vite and not Preact: UI = grid + dialog + settings page; a framework is an extra
  ~10 KB and one more layer that must be checked on the console's WebKit; esbuild is a single binary, builds in ms in Docker.
  Types give the contract with `docs/API.md` (shared `api-types.ts` with the mock server).
- Rendering: a small `h()`/templates + targeted tile updates from SSE patches (by id), no virtual DOM.
- Polyfills — only the necessary ones (modelled on PM's `polyfills.js`), checked against esbuild metadata.
- Own CSS: variables, grid/flex, margin spacing (no flex-`gap`), no `:is/:has`, container queries,
  `aspect-ratio`, `backdrop-filter`; the final list — in `docs/WEBKIT.md` after S3.
- i18n: `locales/en.json` (source) + `ru.json`, flat keys, `t(key, {n})` with pluralization; language: setting →
  console language (if S7 succeeds) → `navigator.language`; CI checker for completeness/unused keys. New language = a file.
- Icons: SVG sprite (monochrome tinted by accent) + PNG icons of known payloads (only for signatures in the database); emoji are not
  used (the console has no fonts for them).

### 5.2 Rules for the console's WebKit (from Transmission experience)
Own dialogs/toasts/dropdowns (no alert/confirm/native select); on the console (UA `PlayStation` →
`html.ps5-console`) links open in the same window, otherwise in a new tab; fetch only to its own origin; animations ≤200 ms
(transform/opacity), disableable; first render from a single `GET state`, SSE after rendering.

### 5.3 D-pad and TV
One visible focus (4 px ring + scale 1.06); own spatial-nav (Arrow* → nearest by projection/deviation),
Enter — action, F2 (Square) — tile menu, Escape — back; Options/other codes — spike S4. Tile ≥192×108 CSS px
at 1080p, font ≥20 px, safe area 5%; TV 6 / tablet 4 / phone 2 columns; sizes S/M/L; 4K via DPR.
Order: on PS5 — "move" mode with ↑↓ buttons, on a phone — drag-and-drop as well.

### 5.4 Design and customization
Minimalism, dark by default + light + auto; flat rounded cards (icon, name, host:port, status).
Status not by color alone: green circle / gray outline / yellow diamond "checking". Accent — palette + hex.
Background: color, 6–10 own SVG patterns with 50–300 % scale (own → under GPL; Hero Patterns are not taken — CC BY), own
picture: chosen on the console's disks (server-side file browser, `<input type=file>` does not work in the PS5 browser) or
uploaded from a phone (cover/contain/tile + dimming). Header text color: auto (WCAG contrast) / swatches / `#rrggbb`.
Built-in photos were removed after the M4 test (M4-NOTES.md). CI check: every asset has an entry in CREDITS.md, no photos.
Settings (`#/settings`, cards): appearance · tiles/groups/order · network (port, intervals, full scan) ·
Payload Manager (API status, check for updates) · shortcut · language · system (export/import, report, rescan) · about.

### 5.5 Development without a console
`npm run dev` = esbuild watch + a Node mock of REST/SSE with realistic scenarios (PM disabled, slow update,
vanished service); jsdom tests of spatial-nav and the reducer; screenshots 1920×1080 and 390×844 on the host (headless,
isolated profile — not the user's Chrome).

## 6. Data model (schema 1)

```json
// signatures.json (in the ELF; the src version additionally stores evidence[])
{ "schema_version": 1, "generated": "…", "sources": ["prosperostore", "pldmgr"],
  "signatures": [ { "id": "transmission", "name": {"en": "Transmission"}, "icon": "transmission",
    "titleid": "…", "ports": [{"port": 9091, "proto": "tcp"}], "url": "http://{host}:9091/transmission/web/",
    "kind": "http", "quiet": false,
    "match": { "process": "^transmission", "http": {"path": "/transmission/rpc", "status": 409,
               "headers": {"X-Transmission-Session-Id": ".+"}, "strong": true}, "version": null },
    "pm_id": "transmission-ps5", "confidence": "high", "verified": false, "source": "…", "version": "…" } ] }
```
```json
// config.json
{ "schema_version": 1, "rev": 12,
  "settings": { "port": 10000, "lang": "auto", "theme": "dark|light|auto", "accent": "#4f8cff", "tile_size": "m",
    "background": {"kind": "color|builtin|pattern|upload", "value": "…", "fit": "cover", "dim": 0.4},
    "health_interval_s": 5, "scan_interval_s": 60, "show_offline": true, "show_unknown": false,
    "scan": {"extra_ports": [], "exclude_ports": []} },
  "groups": [ {"id": "g1", "name": {"ru": "Media"}, "order": 0, "collapsed": false} ],
  "tiles": [
    {"id": "sig:transmission", "signatureId": "transmission", "pinned": true, "hidden": false, "order": 0,
     "groupId": "g1", "override": {}},
    {"id": "man:u1", "signatureId": null, "name": {"ru": "My service"}, "url": "http://{host}:8080/",
     "icon": "upload:u1.png", "check": {"type": "http|tcp|none", "port": 8080, "path": "/", "expect": [200, 401]},
     "pm_id": null, "pinned": true, "hidden": false, "order": 9, "groupId": null} ] }
```
`{host}` is substituted by the browser (the address the page was opened at) — links work both on the console and from a phone.
Runtime tile in `state`: `{id, name, icon, url, state: online|offline|checking|unknown, rttMs, version, source,
pinned, hidden, order, groupId, actions: {open, launch, update, edit}}`. `state.json`: `{ports: {"9091": {sig,
since, lastSeen}}, unknown: [...], pldmgr: {...}}`. API error: `{"error": {"code", "detail"}}` + HTTP status.

## 7. Stages

The console is tested by the **owner**; agents run host tests and mocks, deliver the ELF (path + sha256) and a checklist.
Development is local (no remote/CI until the owner decides): branches in `git worktree`, local merges into `main`
after `make test` + a Docker build. A stage is closed: tests green + the owner ticked the checklist on 12.60.
Estimates are agent working days, excluding waiting for verification.

| M | Scope | Automated tests (agents) | Days |
|---|---|---|---|
| **M0 skeleton + spikes** | Docker (SDK v0.50 + sha256), Makefile, check-imports, LICENSE, README, `src/core` skeleton with a host test; "hello" ELF on :10000; **spike package S1–S7** (below) | Docker build, check-imports, host unit | 3–4 |
| M1 server + minimal UI | http/api/json/config/sse, `GET state`/`events`, manual tiles, health (tcp/http, hysteresis), port lock + fallback 10001–10009, log; front end: grid, tile dialog, spatial-nav, ru/en | host units (parser, router, CSRF, migrations), 50 parallel requests, parser fuzzing; mock + jsdom; i18n checker | 5–6 |
| M2 discovery + shortcut | proclist, (A' rejected: S2 FAIL), quick scan, probe, quiet ports, registry/pinning/"Unknown"; initial 15–20 signatures by hand; shortcut (path per S6 results) | fake services on localhost (HTTP/FTP/telnet + "elfldr" that fails the test on receiving data), timeouts, param.json unit, imports (shortcut only via dynlib) | 5–7 |
| M3a signature pipeline | §3.7, in parallel with M1–M4 in its own worktree | schema, offline mock source, rules on fixtures, cache, probe against mock responses | 4–6 |
| M4 PM + customization | pldmgr.c and buttons; full scan with progress; themes/accent/backgrounds/patterns/upload/sizes/groups/order/icons; export/import | PM mock (all error codes, slow update, disabled API), upload tests, CREDITS checker, screenshots | 5–6 |
| M5 release 0.1.0 | rest mode, watchdog, diag report, performance (first render ≤300 ms, quick scan ≤3 s), entry in payloads.json/icons.json, README ru/en, CHANGELOG, NOTICES | full run, ELF size check | 3–4 |

Total ~25–33 agent days; critical path M0 → M1 → M2; UI, M3a and the PM client run in parallel
(worktrees: `wt-ui`, `wt-signatures`, `wt-pldmgr`). The contract between branches — `docs/API.md` + the schemas of §6.

### M0: spikes for the owner (one test ELF + a test page)
The spikes are not agent code on the console but a **probe ELF `ps5-dash-probe.elf` + a `/probe` page**: the owner
loads the ELF, opens the page on the PS5 and a phone, presses "Run all", then "Download report" →
puts `probe-12.60.json` into `docs/`. Each item writes PASS/FAIL/data to the report and the log.

| # | What | How it is checked | Affects |
|---|---|---|---|
| S1 | `sysctl KERN_PROC` — names of running payloads | list in the report, the owner compares with what is running | level A |
| S2 (**FAIL** on 12.60 → A' rejected) | `KERN_PROC_FILEDESC` sockets (LISTEN ports) + `net.inet.tcp.pcblist` | ports by pid against known ones (Transmission 9091 etc.); calls in a separate thread with a timeout | A' or only B |
| S3 | WebKit features: grid, CSS vars, flex-gap, `object-fit`, `EventSource`, `fetch`, `Intl.PluralRules`, `<input type=file>`, `localStorage`, DPR/resolution | JS detector + visual references that the owner ticks | `docs/WEBKIT.md`, polyfills |
| S4 | Key codes: Arrow*, X, O, Square, Triangle, Options, L1/R1 | "press in turn" on the page | spatial-nav, menu |
| S5 | SSE lives ≥10 min and survives rest mode | event counter on the page | SSE vs polling |
| S6 | In-process shortcut (dynlib, no NEEDED): create → open → delete | buttons on the page + the question "did it appear? did it open?" | in-process shortcut or helper |
| S7 | Console language via dlsym (optional) | value in the report | auto language |
| S8 | PM from our server: `info`/`status` (no mutations) | response in the report | M4 buttons |

M0 checklist (≈30 min): the ELF loads via elfldr and via PM; reloading — one copy; `/probe` opens
on the PS5 (`127.0.0.1:10000`) and from a phone; the report is saved; the shortcut is created and deleted.

### Checklists of the next stages (PS5 12.60)
- **M1:** add/edit/delete a tile from the PS5 (D-pad) and a phone; restart the payload — everything is in place; stop
  a foreign service — the dot changes within interval+1 s; with 10000 busy — 10001 and a notification; ru/en.
- **M2:** run 4–5 payloads (PM, Transmission, HSM, websrv, ftpsrv/etaHEN) → tiles appeared and are named correctly;
  stop → offline; elfldr works after a scan (an ELF loads); the shortcut is created at start and opens the dashboard.
- **M3a:** go through `docs/signatures-review.md`; own payloads are in the database.
- **M4:** "Launch" only for an offline-installed one, disappears after launch; "Update" updates; PM API disabled →
  hint; a full scan does not crash the console/services; backgrounds (built-in, pattern, custom) on TV and phone; export → reset → import.
- **M5:** rest mode → statuses are fresh; two launches in a row — one copy; install from scratch from the PM catalog; the report downloads.

## 8. Risks

| Risk | Prob. | Impact | Mitigation |
|---|---|---|---|
| WebKit 12.60 does not support the features | med | high | S3 before UI, target safari11, no framework, `docs/WEBKIT.md` |
| Probing a "sensitive" port (elfldr) | med | high | quiet ports, connect without data, test with an "elfldr" trap |
| The shortcut hangs the system (AppInstUtil imports) | med | high | dynlib without NEEDED, separate thread, S6; helper fallback |
| FILEDESC/pcblist cut down or hang | high | low | enrichment only; timeout; scan B is already the decision |
| False signatures (shared port/headers) | med | med | ≥2 conditions or strong, manual "This is …", review of low |
| Double copy after an update | med | med | port lock: the new copy kills the old one |
| No PM / API disabled / v2 format | med | low | degrade without buttons; work with v1 |
| Port 10000 busy | low | low | 10001–10009, shortcut to the actual port |
| Config corrupted (power loss) | low | med | tmp+rename+fsync, .bak, defaults |
| ELF size | low | low | gzip, budget, backgrounds as files if exceeded |
| Code/picture licenses | low | med | GPL-compatible sources, CREDITS checker |
| A shortcut without jailbreak leads to a dead page | high | low | expected; in the README |

## 9. Repo principles

- Local until the first release: `~/ps5-dash`, no remote/PR/CI; once a remote exists — PRs to `main`, one per
  logical group, no stacks.
- Conventional Commits; `VERSION` is not created/edited by hand — the release process computes the version from commits.
- Author and committer `xyzroe <i@xyzroe.cc>` (global config, no per-repo); check `git log -1 --format='%an <%ae> | %cn <%ce>'`.
- Commit only named files (no `git add -A`/`.`); store artifacts, cache, `dist/`, logs — no.
- Build only via Docker (`build/build.sh`), SDK pin + sha256, check the fresh release before building; host tests `make test`.
- Workflows (when they appear) — only current major versions of actions (not Node 20), verify with `gh api …/releases/latest`.
- GPL-3.0-or-later: LICENSE, headers, `THIRD_PARTY_NOTICES.md`, `CREDITS.md`.
- Every feature comes with tests; in the handover state honestly what was checked by autotests and what awaits the owner.
- Do not read/write foreign directories (`/data/pldmgr/`, autoloader) — only their API.

## 10. Open questions for the owner (new)

1. Shortcut TITLEID `DASH10000` (we will check for collisions in M3a) — ok?
2. Unidentified open ports ("Unknown service :port") — hide by default (proposal) or show?
3. Launching an ELF bypassing PM (via elfldr :9021) — do you confirm it is out of v1?
4. The M0 test ELF (`ps5-dash-probe.elf` + `/probe` page + JSON report) — is this verification format acceptable?

## 11. Comparison of plans and decisions taken

| Topic | Opus v2 | GLM 5.4 | Result and why |
|---|---|---|---|
| Discovery | scan + signatures; processes — enrichment; pcblist — spike in M3 | 3 levels: processes → scan → probe; pcblist — spike M0 | **Layers A/B/C; A' rejected in practice: S2 FAIL on 12.60 (FILEDESC — error for 99/101 processes, pcblist errno 2)**. Originally: layers A/A'/B/C from GLM, early check (S1/S2 in M0). Processes do not open ports, so the basis is B+C (owner's decision). FILEDESC really works on PS5 (`procinfo.c:272`, HSM), but is not verified for sockets; pcblist is not used anywhere → we do not rely on it |
| Probe/health | probe GET /, score; health 15 s | ≥2 conditions / strong, 5/30 s, hysteresis | **GLM**: fewer false positives and flicker |
| Quiet ports | explicit list (elfldr, klog…) | none | **Opus**: sending data to 9021 = loading garbage as an ELF |
| Signature pipeline | detailed A–E (per DECISIONS) | same + src/compiled, low not in release, 15–20 initial by hand | **Opus A–E + GLM additions** |
| PM Origin | "PM rejects a foreign Origin" | same | **Confirmed** `http_server.c:100-110`: cross-site/foreign Origin/Referer → 403; without them `X-PLDMGR-Request: 1` is required. Server-side proxy only |
| PM buttons | Launch for online with confirmation (option) | hide for online; actions computed by the server | **GLM + owner's decision 4**: hide; `actions` from the server |
| Product role | — | "panel on top of PM" | Network services only, ps5-dash ≠ PM (DECISIONS) |
| API | many small endpoints (tiles/status/settings) | `GET state` + SSE diffs, CSRF marker | **GLM core** (one state, SSE patches, CSRF) + from Opus: info, shortcut, icons, config rev |
| Data layers | single config.json | signatures / state.json / config with override | **GLM**: edits on top of signatures survive a database update |
| Front end | vanilla JS + esbuild, ≤60 KB | Vite + TS + Preact (or plain TS) | **TS + esbuild, no framework**: types for the API contract — from GLM; size and no extra layer on old WebKit — from Opus. Vite + singlefile is not needed — esbuild gives one bundle |
| Shortcut | in-process, dlsym (Leonida) | separate helper (Transmission) | **In-process, helper as a fallback per S6**: both projects work; `deeplinkUri=http://127.0.0.1:<port>/` confirmed in both (`webui_shortcut.h:34`, `icon.cc:59`); in-process is simpler, a helper isolates a hang |
| TITLEID | `PSDH10000` | `DASH00001` | `DASH10000` after a collision check (question 1) |
| M0 | skeleton + hello ELF | skeleton + 7 spikes on the console | **Spikes in M0**, but as a test ELF + `/probe` page + JSON report and the owner's checklist (agents do not touch the console) |
| Stage order | M1 server, M2 tiles, M3 scan, M5 PM+shortcut | M1 server+UI, M2 discovery+shortcut, M4 PM | **GLM**: shortcut earlier (decision "in v1", hang risk — check early) |
| Estimates | S/M/L | 25–33 days | **Days** (GLM), checked against stage scope |
| Risks | list | table with probability | **GLM table** + Opus risks (quiet ports, ELF size) |
| Backgrounds/licenses | Unsplash/Pexels, own SVG, CREDITS checker | Unsplash/Pexels, CREDITS | **Opus** (with CI check; Hero Patterns not taken — CC BY) |
| Single-instance | port lock, "already running" | new copy kills the old one | **GLM**: an update through PM will not leave the old copy |
| Process | PR/CI | local worktree merges until release | **GLM = DECISIONS** (local, Docker, SDK v0.50) |
