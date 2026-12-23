# ps5-dash — work plan

Status: v2 (2026-12-19), owner decisions from `docs/DECISIONS.md` taken into account. No application code yet.
Target firmware: **12.60**. Default port: **10000**. License: **GPL-3.0-or-later**. Languages: ru + en.

## 1. Summary, goals, non-goals

ps5-dash is a payload (ELF) for a jailbroken PS5: a built-in HTTP server serves a dashboard page with tiles for all of the console's web services (Transmission, Payload Manager, Leonida, websrv, ftpsrv, klog…), each with a link and an online/offline indicator.

Goals:
- Auto-discovery: port scan on the console + identification by a signature database; manual add/edit of tiles.
- The page works in the PS5 browser (D-pad, 1080p/4K) and on a phone.
- Customization (theme, accent, tile size, groups, order, icons, background, language, polling interval).
- Minimal risk to the console: read-only, no kernel patches, no writes outside its own folder.

Non-goals (v1): own launching/managing of other payloads bypassing Payload Manager (buttons only via the PM API), proxy to services, authorization/PIN, HTTPS, scanning other LAN hosts (only the console itself).

## 2. What we reuse from existing projects

| What | From | Note |
|---|---|---|
| SDK ps5-payload-sdk v0.50 (download, cache `.deps/`) | `~/ps5work/Transmission-PS5/scripts/deps.sh` (SDK_URL `ps5-payload-dev/sdk`) | v0.50 knows FW up to 14.xx; keep one version for all projects |
| Build + import check | `Transmission-PS5/build.sh`, `scripts/build-elf.sh`, `scripts/check-imports.sh`, `allowed-imports.txt` | Mandatory: the loader rejects an ELF with extra imports |
| Embedding files in the ELF (asm incbin) | `Transmission-PS5/src/asm/` | For static files (gzip) |
| Process list (sysctl KERN_PROC) | `Transmission-PS5/src/manager/procinfo.c` | Basis of "what is running" |
| Security model | `Transmission-PS5/docs/payload-safety-notes.md` | No sandbox, uid 0 — read before coding |
| Payload API (port 8084, `info`/`status`/`update`/`launch`) | `~/ps5work/ps5-payload-manager/PAYLOAD_API.md` (checked against the sources: `src/main.c`, port 8084) | Buttons in tiles (M5), see §3(e); a client example in C is there too |
| Catalog format (`payloads.json`, `icons.json`) | `Transmission-PS5/payloads.json`, `PS5HomeScreenManager/payloads.json`, `ps5-payload-manager/CUSTOM_REPOSITORIES.md` | We publish ps5-dash in the PM catalog; PNG icons ~128×128, WebP not allowed |
| Web server v2 + mobile-first UI + home-screen shortcut | `~/ps5work/leonida-enhanced-edition/src`, README (port 1986, `/api/shortcut`) | Idea of a home screen shortcut/icon |
| Home-screen shortcut (v1) | `leonida-enhanced-edition/src/webui_shortcut.h`: `/user/app/<id>/sce_sys/{param.json (deeplinkUri = page URL), icon0.png}` + `sceAppInstUtilAppInstallTitleDir` (resolved via `wu_sym`, fallback `AppInstallAll`), removal `sceAppInstUtilAppUnInstall`; HSM (port 9797) — an example of working with the home screen DB | Mandatory in v1 (M5), temporary icon |
| i18n: `locales/en.strings` + `ru.strings` + Node checkers | `Transmission-PS5/locales`, `tools/` | Same format, completeness checker in CI |
| CI: build/tests/release workflows | `Transmission-PS5/.github/workflows/{build,tests,release}.yml`, `leonida…/payload-manager.yml` | Already on checkout@v7, cache@v6, upload-artifact@v7, setup-node@v7 |
| SDK Docker image | `leonida…/build/Dockerfile`, `ps5-payload-manager/Dockerfile.sdk` | For a reproducible build in CI |
| Front-end mock server | `ps5-payload-manager/frontend/mock-server.js`, `serve.py` | UI development without a console |

### M3a. Pipeline for the initial signature database (decisions 2/6 + owner's clarification 2026-12-19)
A separate stage, independent of the payload's C code: its own `git worktree`, its own PR, run by an agent/CI on the host, not on the console. Tool `tools/catalog-scan/` (Node, no dependencies except `gh`).

**Sources are pluggable** (`tools/catalog-scan/sources/*.mjs`, common interface `list() → [{titleid, name, kind, category, description, version, source_repo, artifact_url, sha256, icon_url}]`):
- store catalogs: first — `darkxex/ps5-homebrew-catalog` (ProsperoStore; 309 `apps/<TITLEID>.json` entries, checked 2026-12-19) + the aggregate `https://prosperostore.net/api/v1/index.json`;
- Payload Manager `payloads.json` (official PM repository/mirror + `Transmission-PS5`, `PS5HomeScreenManager`) — provides `pm_id` for buttons;
- local `~/ps5work/*`, `~/PS5HomeScreenManager`, `elfs/`, `testelfs/` — an additional source (sources are already on disk);
- new stores are added with a single adapter.

**A) Ingest.** Shallow clone (`--depth 1`) or `gh api` of the catalog + index.json; normalization, dedup by `source_repo`/titleid. Pre-filter by kind/category/description (keywords server/web/ftp/http/remote/manager/klog/port) → "candidates with a network service"; the rest (without a network service) are discarded: ps5-dash shows only network services, there is no separate "launch-only" list.

**B) Script stage without LLM.** For each entry: README, file tree, topics (`gh api`), **sources are the main path**: `source_repo` at the version tag (shallow clone/tarball into `$TMPDIR/catalog-scan/<titleid>/`, outside the repo, each entry in its own new directory); we do NOT download the artifact and do NOT scan binaries if sources are available. Fallback only when sources are absent/closed (no `source_repo`, repo private/deleted): download the artifact with sha256 verification, unpack the zip / ELF as is (ffpfsc/pkg — only `strings`, no execution), confidence no higher than low/medium. Grep of sources (and `strings` in the fallback): `bind|listen|htons\(|#define \w*PORT|:\d{4,5}|http://`, "port" in the README; `sce_sys/param.json`. Result — `evidence.jsonl`: `{titleid, version, port, proto?, file:line|binary-offset, snippet, rule, confidence}`. Confidence rules: README+source match = high; a single place = medium; only strings = low. Unambiguous entries immediately become signatures.

**C) LLM stage only for ambiguous cases** (port conflict, only low, no protocol/path): shards of 15–20 entries, cheap models in parallel (`sessions_spawn` with collect and `outputSchema`, input — only an evidence slice and README excerpts, not the whole repo), then one pass of consolidation/conflict resolution. Output — `signatures.json` entries: `id, name, ports, kind, probe {path, expect: title/header regex, status}, icon, confidence, evidence[], source, titleid, version, pm_id`.

**D) Cache and incrementality.** Key `titleid+version+sha256` (`.cache/catalog-scan/`, in `.gitignore`); a rerun processes only what changed. GitHub: a single token (`github-pat`/`gh`), ≤1 request/s, tracking `X-RateLimit-Remaining`, retries with backoff on 403/429/5xx, ETag/`If-None-Match`. Only `signatures.json` and `docs/signatures-sources.md` (evidence slice for accepted signatures) are committed; artifacts and the full JSONL — no (the full one is a CI artifact).

**E) Manual validation.** `docs/signatures-review.md` — list of low/medium-confidence entries (port, how to check, expected response) for the owner on PS5 12.60; after checking — flag `verified: true`.

Autotests: schema, id uniqueness, no port+match conflicts among high, response fixtures → matcher, unit tests of regexes on saved README/strings.

Estimate: ~309 entries, expected 40–70 with a network service. A+B: ~1500–2500 GitHub API calls (within the 5000/h limit of one token), artifact downloads ~2–5 GB in transit, ~30–60 min for the first run, a rerun — minutes. C: ~15–30 ambiguous entries → 2–3 shards × ~30–60 thousand tokens of a cheap model + consolidation ~30 thousand Sonnet tokens; total ≲300 thousand tokens. Tool development: 1–2 agent days (S–M).

Already confirmed (sources/README, 2026-12-19):

| Service | Port | Type | Source |
|---|---|---|---|
| elfldr | 9021 (9020 — old/log) | ELF receiver — **connect only, no data** | README shsrv/ftpsrv/etaHEN, `Transmission-PS5/src/manager/launch.c` |
| Payload Manager | 8084 | HTTP + API | `ps5-payload-manager/src/main.c:135` |
| Transmission (WebUI/RPC) | 9091 (+9092 file picker) | HTTP | `Transmission-PS5/src/common/ps5tm_common.h` |
| Leonida EE | 1986 (lock 47991, not HTTP) | HTTP | `leonida…/src/webui_server.h` |
| HomeScreenManager | 9797 | HTTP | `PS5HomeScreenManager/src/main.c`, README |
| websrv | 8080 | HTTP | README ps5-payload-dev/websrv |
| ftpsrv | 2121 | FTP banner | README ps5-payload-dev/ftpsrv |
| klogsrv | 3232 | TCP log stream (not HTTP; do not send data) | README ps5-payload-dev/klogsrv |
| shsrv | 2323 | telnet | README ps5-payload-dev/shsrv |
| etaHEN | 9081 klog, 1337 FTP (opt.), 9090 PKG installer, 12800 PKG installer V2 WebUI, 8000 Discord RPC (opt.), 9021 elfldr | various | README etaHEN/etaHEN |

## 3. Service discovery

### (a) Port scan
- The payload scans itself, `connect()` to `127.0.0.1` (no network, no load on the LAN). Non-blocking sockets + `poll`, up to ~32 at once, timeout 150–300 ms (localhost answers RST instantly).
- Only the console itself is scanned. Modes: "quick" (default) — ports from `signatures.json` + user `extra_ports` (<1 s); "full" — 1–65535 (~64 in parallel ≈ 10–60 s) only on a separate command, with progress.
- Safety: only TCP connect + immediate close; do not send data to unknown ports in full mode, except a safe HTTP probe (see b). Do not touch debugger/kernel ports (exceptions in the config: 9020/9021 elfldr — connect without sending data, otherwise garbage could be "loaded" as an ELF!).
- Sockets listening only on the console's IP (not on 0.0.0.0) — additionally try its LAN IP (`getifaddrs`).
- The initial port list is the M3a table (§2); "quiet" (connect without data) by default: 9020, 9021, 3232, 9081, 9090, 47991. ps5-dash itself is 10000 (excluded from results).

### (b) Identification
- Probe on an open port: `GET / HTTP/1.0` with a 1 s timeout, read ≤16 KB; extract status, `Server`, `<title>`, favicon; then optionally paths from signatures (`/api/v1/info`, `/transmission/web/`, `/api/status`).
- Non-HTTP: read a banner for 300 ms without sending (FTP "220 …"). Services without HTTP are shown as "service without a web UI" (hidden by default).
- The signature database is JSON, embedded in the ELF + updatable by the user (`signatures.local.json`) and, later, by URL from GitHub. A match: port (+), title/regex, header, path+JSON key; score, the maximum wins. Unidentified HTTP → an "Unknown :port" tile with the title.

### (c) System mechanisms
- Process list (`sysctl KERN_PROC`) — works, already in Transmission. Gives payload names (`ki_comm`) but not ports.
- Process sockets: FreeBSD `KERN_PROC_FILEDESC` / `net.inet.tcp.pcblist` — **not verified** on PS5, may be cut down; check with a spike in M3 (if it works — port→process without a scan).
- Payload Manager API: gives installed copies and versions by catalog id, but not ports and not a general "what is running" list (API level 1). Used for buttons in tiles, see (e).
- Files: `/data/…` payload folders (`/data/Transmission`, PM storage) — an "installed" heuristic, fragile.
- Conclusion: the main mechanism is scan+signatures; processes and PM are enrichment. Kernel hacks are not needed and we do not do them.

### (e) Payload Manager buttons in tiles (decision 4)
Checked against `PAYLOAD_API.md` and `ps5-payload-manager/src/main.c` (port 8084, API level 1):
- The browser **does not call** PM directly: PM rejects POSTs with a foreign `Origin`/`Referer` (a page on :10000 is another site). Chain: UI → `POST /api/v1/pm/{action}?id=` to ps5-dash → ps5-dash server → `127.0.0.1:8084`.
- `GET /api/v1/info` — at start and every N minutes: whether PM exists, `api` ≥1, `enabled` (if `false` — buttons hidden, hint "enable the API in the PM settings").
- `GET /api/v1/status?id=<pm_id>` — for tiles with `pm_id` (from a signature or manual binding): `installed`, `slots[]`, `installed_version`/`latest_version`, `update_available`, `updatable`/`reason`, `stale`. Cached on the server; `refresh=1` only on the "Check for updates" button (PM limits to 2 min).
- `POST /api/v1/update?id=|slot=` with the header `X-PLDMGR-Request: 1`, no body — the "Update" button (if `update_available && updatable`). Long (tens of seconds) → a separate worker thread, timeout ≥120 s, progress in the UI via SSE.
- `POST /api/v1/launch?id=|slot=` (same header) — the "Launch" button only on offline tiles; hidden/with confirmation when online (PM launches a second copy, never stops). With several copies (`ambiguous_slot`) — slot choice in the UI.
- `ok:false` errors (`api_disabled`, `ambiguous_slot`, `local_slot`, `source_removed`…) are shown in a toast by the i18n key.
- Dependency: the `PAYLOAD_API.md` v1 format; if `api` is higher than known — work by v1, if PM is absent — no buttons, everything else works. Autotests: a PM mock (Node) with responses from the document, including errors and a slow update.

### (d) Manual mode
Add/edit/delete a tile: name, URL (host/port/path, may be external), icon, group, status check (http/tcp/none). Tiles found by the scan can be "pinned", renamed, hidden.

Priority: manual tiles + status (M2) → signature database (M3a) → quick scan (M3) → PM buttons, shortcut, processes, full scan (M5).

## 4. Architecture

- Payload in C (SDK, clang, like Transmission/Leonida). Alternatives (Python/Node on the console) do not fit. A single ELF, no extra processes; single-instance via a lock port.
- HTTP server: own minimal one on `poll` (or take it from the Leonida web server v2 — evaluate the code in M1); keep-alive is not required; request size limits.
- Port: **10000** by default (not used by any known payload from the M3a table), configurable; if busy — a notification and the next free one 10001…10009.
- REST API (`/api/v1`):
  - `GET info` — version, FW, IP, uptime.
  - `GET tiles`, `PUT tiles` (the whole list, with a revision), `POST tiles`, `PATCH/DELETE tiles/{id}`.
  - `GET status` — statuses of all tiles (server cache); `GET events` — SSE with changes.
  - `POST scan?mode=quick|full`, `GET scan` — progress/results; `POST scan/accept`.
  - `GET/PUT settings`; `GET signatures`; `GET/POST backup` (JSON export/import).
  - `GET icon/{name}` — built-in icons; `POST icons` — upload your own (≤256 KB PNG/SVG).
  - `POST background` — background upload (JPEG/PNG ≤4 MB, the server stores it in `/data/ps5-dash/bg/`); `GET bg/{name}` — built-in backgrounds.
  - `GET/POST pm/{info|status|update|launch}` — proxy calls to PM (§3e).
  - `GET/POST shortcut` (`install|remove`) — home-screen shortcut.
- Storage: `/data/ps5-dash/config.json` (+ `config.json.bak`, atomic write tmp+rename, `schema_version` and migrations), `icons/`, `signatures.local.json`, `log.txt` with rotation.
- The health check is done by the **server** (TCP/HTTP to 127.0.0.1, interval from settings, 15 s by default; in parallel, 1 s timeout). The browser cannot: CORS/no-cors gives only opaque responses, different ports = different origins. External URLs (not the console) are also checked by the server.
- Status delivery: SSE with a fallback to polling `GET status` (whether `EventSource` exists on 12.60 is an item of the M1 feature test).
- Home-screen shortcut (v1): like Leonida — `/user/app/PSDH10000/sce_sys/param.json` with `deeplinkUri` = `http://127.0.0.1:10000/`, `icon0.png` 512×512 (temporary icon, to be replaced later), registration `sceAppInstUtilAppInstallTitleDir` (resolved by `dlsym` at runtime so as not to add a NEEDED import — lesson from the Leonida 1.3.0 bisection), removal `sceAppInstUtilAppUnInstall`. The title ID must be clarified so as not to collide with HSM (PPSA97979). "Create/delete shortcut" buttons in settings; auto-creation on first start is an option.
- Static files: the built `index.html/app.js/app.css` (gzip) are embedded in the ELF via incbin; `Content-Encoding: gzip`, ETag. Dev mode: serve from `/data/ps5-dash/www` if the folder exists.

## 5. Front end

- Vanilla JS (ES2017, no transpiler at runtime) + CSS; esbuild build (target `safari12`) → a single bundle; no frameworks, budget ≤60 KB gz.
- PS5 WebKit compatibility on 12.60 (web search was unavailable at the time of v2, data not confirmed; the reference is ~Safari 12–13 by UA, jailbreak chains of this FW line do not go through the browser, the browser is stock and updated by Sony; the exact picture will come from the M1 feature test that the owner will run on 12.60): grid and flex — yes, CSS variables — yes, flex `gap` — no (use margin), `aspect-ratio`/`:has`/container queries — no, `?.`/`??` — no (transpile), `fetch`/Promise — yes. A feature-test page in M1 on a real console.
- D-pad: the PS5 browser moves a pointer cursor; we make our own spatial navigation (arrows/Enter/Escape → geometric search for the nearest focusable element), a large visible focus, Gamepad API — optional, to be checked.
- Responsiveness: grid `repeat(auto-fill, minmax(var(--tile), 1fr))`; TV: large font, 5% overscan padding, `rem` from width; phone: 2 columns, bottom buttons; 4K = scaling via `devicePixelRatio`.
- Design: minimalism, cards with an icon, name, host:port, a status dot (green/gray/yellow "checking"); dark/light/auto, accent (palette + custom hex), background (color; built-in pictures and patterns; uploading your own picture with a choice of cover/contain/tile and dimming for readability), sizes S/M/L, groups with collapsing, drag-and-drop on a phone and a "move" mode with buttons on the PS5.
- Icons: a built-in SVG set (monochrome, tinted by accent) + icons of known payloads from signatures + uploading your own.
- Built-in backgrounds: 6–8 photos (compressed JPEG ~1920×1080, ≤250 KB each, in the ELF or in a separate folder if the ELF > 1 MB) from **Unsplash/Pexels** (the licenses allow free use and distribution as part of software without attribution; we credit the author in `docs/CREDITS.md` anyway) or CC0 from Wikimedia Commons; + 6–10 SVG patterns (CC0/MIT: Hero Patterns is CC BY 4.0, requires attribution; preferably generate our own SVG patterns, then they fall under the project's GPL). Before adding each file — record the source and license in CREDITS.md, a CI check that every asset has an entry.
- i18n: a key mechanism with pluralization; `locales/en.json`, `ru.json` (CI check of completeness and unused keys; en is the fallback), language choice in settings, auto-detection by `navigator.language`. A new language = one file.

## 6. Data model (draft)

```json
// config.json
{ "schema_version": 1, "rev": 12,
  "settings": { "theme": "dark|light|auto", "accent": "#4f8cff", "tile_size": "m", "lang": "ru",
    "background": {"type": "color|builtin|pattern|image", "value": "#101418", "fit": "cover", "dim": 0.4},
    "status_interval_s": 15, "show_offline": true, "show_unknown": false, "port": 10000, "shortcut": {"installed": false},
    "scan": {"auto_quick_on_start": true, "extra_ports": [], "exclude_ports": [9020, 9021]} },
  "groups": [ {"id": "g1", "name": "Media", "order": 0, "collapsed": false} ],
  "tiles": [ {"id": "t1", "name": "Transmission", "url": "http://{host}:9091/transmission/web/",
    "icon": "builtin:transmission", "group": "g1", "order": 0, "hidden": false,
    "source": "manual|scan|pm", "signature": "transmission", "pm_id": "transmission-ps5",
    "check": {"type": "http|tcp|none", "port": 9091, "path": "/", "expect": [200, 401]} } ] }
```
`{host}` is substituted by the browser (the IP the page was opened at) — links work both on the PS5 and from a phone.

```json
// signatures.json
{ "version": 1, "signatures": [ { "id": "transmission", "name": "Transmission", "icon": "transmission",
   "ports": [9091], "kind": "http", "path": "/transmission/web/",
   "match": [ {"probe": "/transmission/rpc", "status": 409, "header": "X-Transmission-Session-Id"} ],
   "pm_id": "transmission-ps5", "process": "transmission_d", "quiet": false,
   "source": "Transmission-PS5/src/common/ps5tm_common.h" } ] }
```
Status (runtime, not stored): `{ "id": "t1", "state": "online|offline|unknown", "latency_ms": 3, "checked_at": 1766180000 }`.

## 7. Stages

Console tests are done by the **owner** (agents do not touch the console). For each stage agents run autotests and mocks in CI and locally themselves; the PR contains a manual-check checklist that the owner ticks on PS5 FW 12.60. A stage is closed when CI is green + the checklist is ticked.

| M | Scope | Autotests/mocks (agents) | Size |
|---|---|---|---|
| M0 skeleton | structure, deps.sh (SDK v0.50), build.sh, check-imports, hello ELF, CI build+tests+release, LICENSE GPL-3.0-or-later, README | CI build, check-imports against allowed-imports.txt, ELF artifact | S |
| M1 server+static | HTTP server, incbin, `/api/v1/info`, port lock, port 10000 + fallback, log, browser feature-test page | host build of the server (POSIX), curl tests, 50 parallel requests, request parser fuzzing, size limits | M |
| M2 tiles+status | config.json (atomic, migrations), CRUD API, health checker, SSE/polling, grid UI, D-pad, ru+en | C unit (config, migrations, health), Node mock server for the front end, page tests (jsdom/Playwright on the host), i18n checker | L |
| M3a signature pipeline | §2 M3a: `tools/catalog-scan/` (source adapters, A–E), `signatures.json`, `signatures-sources.md`, `signatures-review.md` | schema, fixtures → matcher, rule unit tests, offline mock source for CI, cache check | S–M |
| M3 scan+identification | quick/full scan, probe, "quiet" ports, "found" UI, pcblist/filedesc spike | host fake services on localhost (HTTP/FTP/telnet/"elfldr" that fails the test if it received data), timeout test | M–L |
| M4 customization | themes/accent/background (built-in+patterns+upload)/sizes/groups/order/icons/language/interval, export/import | settings page tests, file upload test (size/type), asset CREDITS checker, visual snapshots 1080p/phone on the host | M |
| M5 integrations/release | PM buttons (§3e), home-screen shortcut, processes, entry in payloads.json/icons.json, docs, CHANGELOG | PM API mock (all responses/errors/slow update), param.json build unit, import check (shortcut functions only via dlsym) | M |

Owner's manual-check checklists (PS5, FW 12.60):
- **M0:** the ELF loads via elfldr 9021 and via PM; a notification/line appears in `/data/ps5-dash/log.txt`; reloading — an "already running" message.
- **M1:** `http://127.0.0.1:10000` opens in the PS5 browser and `http://<IP>:10000` from a phone; the feature report is sent to `docs/browser-12.60.json` (by the "Send" button on the page); with 10000 busy — switch to 10001 with a notification.
- **M2:** add/edit/delete a tile from the PS5 (D-pad) and from a phone; after a console restart the tiles are in place; stop/start Transmission — the dot changes within interval+1 s; ru/en switching.
- **M3a:** go through `docs/signatures-review.md` on PS5 12.60 (run the payload, open the port/path, tick); check that the payloads in use are in `signatures.json`.
- **M3:** run 4–5 payloads (PM, Transmission, HSM, websrv, ftpsrv/etaHEN) → the quick scan finds and names them correctly; the full scan does not crash the console and services; elfldr works after a scan (an ELF load goes through).
- **M4:** every setting applies without a reboot; a built-in background, a pattern and an uploaded custom background on a 1080p/4K TV and a phone; export → reset → import restores everything.
- **M5:** on a PM tile: the version is visible, "Update" updates, "Launch" launches an offline payload; with the PM API disabled — a clear hint; the shortcut is created, appears on the home screen, opens the dashboard, is removed by the button; installing ps5-dash "from scratch" from the PM catalog.

In parallel (separate `git worktree`s, each its own PR to main): after M0 — front end on a mock server ‖ C server (M1) ‖ M3a (host only); in M3 the "found" UI ‖ the scanner in C; M4 is almost entirely front end ‖ M5 integrations in C.

## 8. Risks and open questions

Risks: a cut-down WebKit (solved by the feature test in M1); probing "sensitive" ports (elfldr, debuggers) — only exceptions and connect without data; load of the full scan; port conflict; ELF size (static gzip, ≤1 MB); FW differences.

Decided (owner, 2026-12-19, `docs/DECISIONS.md`):
1. Default port — 10000.
2. Scan of a list of known ports; the list is built by the M3a pipeline from store catalogs (ProsperoStore etc.), PM payloads.json and local projects, then extended manually; a full 1–65535 scan only on a separate command.
3. We scan only the console itself.
4. Payload Manager — tiles with buttons (launch/update) via the PM API (§3e).
5. Home-screen shortcut/icon — in v1, temporary icon.
6. Mandatory services — per the M3a results.
7. No PIN needed.
8. License GPL-3.0-or-later.
9. The owner tests the console; target FW 12.60.
10. i18n mechanism, languages ru + en.
11. Background — uploading your own picture + built-in pictures/patterns.

New questions:
0. Besides ProsperoStore — which other stores/catalogs to connect in M3a?
1. Title ID for the shortcut (I suggest a `PSDH10000`-like one, not colliding with HSM/Leonida) — acceptable, or do you have your own ID scheme?
2. Built-in photo backgrounds: Unsplash/Pexels (no attribution, but not CC0) acceptable, or only CC0/own?
3. The "Launch" button on an already online tile: hide it entirely or show it with a confirmation (PM will launch a second copy)?
4. Create the shortcut automatically on first start or only by button?

## 9. Repo principles

- PRs to `main`, one PR per logical group, do not stack.
- Conventional Commits; we do not edit `VERSION` by hand — the release workflow computes the version from commits (`feat:` minor, `fix:` patch, `feat!:` major).
- Commits by `xyzroe <i@xyzroe.cc>`; squash-merge `gh pr merge --squash --author-email i@xyzroe.cc`.
- Workflows only on current major actions (not Node 20): checkout@v7, cache@v6, upload-artifact@v7, setup-node@v7 — verify before editing via `gh api repos/actions/<name>/releases/latest`.
- License: GPL-3.0-or-later (decided; reuse of Transmission-PS5 code).
- Every feature comes with tests (unit for parsers/signatures on the host, front-end page tests on a mock server); the owner checks on the console per the stage checklist (§7); in the PR state honestly what was checked by autotests and what awaits manual checking.
