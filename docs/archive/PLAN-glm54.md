# ps5-dash — work plan (independent variant, GLM 5.4)

Date: 2026-12-19. Status: draft for owner review. Takes into account the decisions from `docs/DECISIONS.md`
(port 10000, signature database from the stores, sources take priority over binaries, GPL-3.0-or-later, firmware 12.60,
ru+en, local development until release, Docker build, SDK v0.50, tiles only for network services,
"Launch" is hidden for running services, the shortcut is created at launch, built-in backgrounds + uploading your own).
Written without reading `PLAN.md` — this is a second, independent view.

## 1. Summary, goals, non-goals

**Summary.** A PS5 payload (a single ELF) with a built-in HTTP server on port 10000. The page is a grid of tiles
for the console's web services (the web UIs of other payloads): each has a link, an icon and an online/offline indicator.
It is populated in three ways: auto-discovery on the console itself, integration with Payload Manager, manual addition.

**Main principle: a "thick" server, a "thin" client.** Everything network-related (port scan, service polling,
calls to Payload Manager) is done by the C server. The browser only talks to `127.0.0.1:10000`
and receives a ready-made state. Reasons: (a) the Payload Manager API rejects requests with foreign Origin/Referer —
it is impossible from our page's JS in principle; (b) the console's old WebKit should not be made to run fetches
against a dozen ports; (c) a phone/PC on the LAN sees the same picture without CORS.

**Goals (v1 = 0.1.0)**
1. Open `http://<console-ip>:10000` (or the home-screen shortcut) and immediately see which services are running.
2. Discover services without manual work: process list + scan of known ports + HTTP probe against signatures.
3. Launch a stopped service from its tile (via Payload Manager), update it if an update is available.
4. Work in the PS5 browser (D-pad, TV), on a phone and in a desktop browser; ru + en.
5. Configure: order, hiding, groups, background (built-in or custom), language.
6. The signature database is a reproducible pipeline from the stores (sources take priority), with evidence for every entry.

**Non-goals (v1)**
- Stopping/killing processes (Payload Manager does not stop payloads; risk of hanging the console).
- Managing downloads/settings of other services — only navigating to their web UI.
- LAN devices, mDNS/UPnP discovery, access from the internet.
- PIN/password, users, multi-account.
- Our own payload installer from the stores (Payload Manager does that; we are only a "panel on top").
- Mobile app, cloud sync of the config.
- A full 1–65535 scan as a regular operation — only on a separate command (owner's decision).

## 2. What we reuse (paths)

| What | Where to get it | How we use it |
| --- | --- | --- |
| Docker build | `~/ps5work/leonida-enhanced-edition/build/{Dockerfile,build.sh}` | Take as the basis: ubuntu:26.04 + clang-18, image tagged by the Dockerfile sha256, checkout in `/src`. Change `SDK_TAG` to a fresh release (Leonida's Dockerfile has v0.42 — outdated) and the zip's sha256. Leonida's extra packages (nasm, cmake, ninja) — only if needed. |
| SDK | ps5-payload-sdk, as of 2026-12-19 v0.50 | Pin the version and sha256 in the Dockerfile; before building run `gh api repos/ps5-payload-dev/sdk/releases/latest`. |
| Minimal HTTP server in C | `~/ps5work/leonida-enhanced-edition/src/webui_server.h` (236 lines: listen, thread, reply, JSON, settings) | Server skeleton: add a REST router, SSE, static files with gzip. |
| HTTP + SSE | `~/ps5work/ps5-payload-manager/src/http_server.c` (`/events`, `text/event-stream`, line ~1141) | SSE implementation and Origin/Referer checking for mutations — we carry the approach over. |
| Process list | `~/ps5work/ps5-payload-manager/src/process_mgr.c` (`sysctl` kern.proc) | Works on the console (verified by Payload Manager) — the basis of "instant" discovery. |
| Home-screen shortcut | `~/ps5work/Transmission-PS5/src/icon-helper/ps5tm_icon_helper.c`, `src/manager/icon.cc` | A separate short-lived process: `libSceIpmi` strictly before `libSceAppInstUtil`, `/user/app/<TITLEID>/sce_sys/{param.json,icon0.png}`, `sceAppInstUtilAppInstallTitleDir` (obfuscated name via `kernel_dynlib_resolve`), a thread with a timeout, request/result files. `param.json` with `deeplinkUri: http://127.0.0.1:10000/` is a ready-made web-shortcut mechanism. |
| System calls via dlopen | `~/ps5work/Transmission-PS5/src/manager/syssvc.cc` (+ section 8 of CLAUDE.md) | Console language (code 8 = Russian), libSce* load order, hang protection (probe/skip files). Only if auto language selection is needed. |
| Input in the PS5 browser | `~/ps5work/Transmission-PS5/CLAUDE.md` sections 5 and 8 | Console-verified facts: D-pad = `ArrowUp/Down/Left/Right`, Square = `keydown F2` (keyCode 113), no `getGamepads()`, no `prefers-color-scheme`, native `<select>`/file chooser are unusable, use our own dialogs instead of `alert()`, open links in the same window on the console. |
| Polyfills and build target | `~/ps5work/ps5-payload-manager/frontend/{src/polyfills.js,vite.config.js,package.json}` | Vite target `es2015, safari11`, `vite-plugin-singlefile` (a single HTML in the ELF), a minimal set of polyfills. |
| Mock server for the UI | `~/ps5work/ps5-payload-manager/frontend/mock-server.js` | Idea: the frontend is developed on a PC against a mock API, without the console. |
| Host tests of the core | `~/ps5work/Transmission-PS5/src/icon-helper` (`PS5TM_HOST_TEST`), `tests/` | The same technique: the POSIX core is compiled on Linux/macOS, system calls are stubs. |
| Port signatures | `~/ps5work/*/payloads.json`, `~/PS5work/PS5HomeScreenManager/{payloads,icons}.json`; `~/ps5work/Transmission-PS5/docs/payload-safety-notes.md` | Only as a **supplement** to the database from the stores (owner's decision) and as seed data for mocks. |
| Licenses | GPL-3.0 for Transmission, HSM, Payload Manager (check each LICENSE when copying) | Copy code only from GPL-compatible projects, file-for-file with a provenance header; everything goes in `THIRD_PARTY_NOTICES.md`. Do not read/write `/data/pldmgr/` and `ps5_autoloader/` — only through the API. |

`~/PS5HomeScreenManager` and `~/ps5work/PS5HomeScreenManager` are the same commit 7110e7c (v2.5.0); a duplicate is not needed.

## 3. Service discovery

Three independent tile sources merged into one registry. Priority on field conflicts:
**manual > auto-discovered > built-in signature**.

### 3.1. Registry and data "layers"
- `signatures.json` — the database built into the ELF of "what a service is and how to recognise it" (generated by the pipeline, see 3.5).
- `discovered` — a runtime layer in memory + on disk (`state.json`): what is actually found on the console right now.
- `config.json` — the user's manual layer (edits, order, hidden, own tiles).
- A tile appears automatically when a signature matches; the user can "pin" it (pinned) — then it
  stays visible even when offline. An unpinned and vanished one goes away after N minutes. A tile without a network service
  (per the pipeline filter) does not enter the database — we keep no separate list.

### 3.2. Level A — process list (instant, no ports)
`sysctl` kern.proc (as in `process_mgr.c`) every ~5 s. A signature may contain `match.process` (a regex on the payload
file name, e.g. `^ftpsrv.*\\.elf$`). Match → "process is running", the port is taken from the signature, the state
awaits confirmation by a probe. Pro: catches services on a non-standard port and without HTTP. Con: the process name is often
`payload.elf` — then level A is silent, and levels B/C work.

### 3.3. Level B — scan of known ports
- The port list = the union of `ports[]` of all signatures (usually 20–60 values) + ports of manual tiles.
- Non-blocking `connect()` to `127.0.0.1`, timeout 250–300 ms, parallelism 16, TCP only (UDP is out of v1).
- Frequency: every 60 s + at start + on command. The load on the console is minimal.
- An open port → a candidate; then level C.

### 3.4. Level C — HTTP probe (identification + health)
For a candidate, 1 request `GET <probe.path>` is made (usually `/`), timeout 2 s, at most ~32 KB is read.
A signature is considered confirmed when these match: status code + substring in the body + header (`Server`, `Www-Authenticate`)
— at least 2 of 3, or an explicit "unique" match (marked in the signature as `strong: true`).
- Several signatures on one port — the one with more matched conditions wins; otherwise an "Unknown
  service :port" tile with a "This is …" button (choose from a list) or "Custom service".
- **The health check is done by the server** (not the browser): interval 5 s for on-screen/pinned tiles, 30 s for the rest.
- Hysteresis: offline only after 2 consecutive failures, online after 1 success; indicator anti-flicker.

### 3.5. Signature pipeline from the stores (stage M3a, separate from the payload)
Details are approved in DECISIONS.md (`tools/catalog-scan/`: ingest → scripts without an LLM → LLM for ambiguous cases →
`signatures.json` with evidence). I add, from the consumer's point of view:
- Output — `signatures.src.json` (committed) + the built `signatures.json` (committed, goes into the ELF).
- Every entry must have at least one piece of evidence (source file:line or a `strings` artifact) and
  `confidence: high|medium|low`. `low` does not enter the release database — only a list for the owner to review.
- Starter: 15–20 of the best-known network payloads are entered manually from their READMEs (M2), so as not to wait for the pipeline.
- The database schema version is in the file; the server checks `schema_version` at start and rejects an incompatible one.
- Host unit test: a probe of each signature against a mock response (saved real headers/first bytes
  of pages), so a broken signature is visible without a console.

### 3.6. Payload Manager (system mechanism — assessment)
Studied: the stable level-1 HTTP API (`~/ps5work/ps5-payload-manager/PAYLOAD_API.md`), port 8084:
- `GET /api/v1/info` — version, `enabled` (the user can disable the API).
- `GET /api/v1/status?id=<catalog id>` — installed copies, `update_available`; `refresh=1` — with catalog download,
  rate limit 2 min. Without refresh — cheap.
- `POST /api/v1/update?id=|?slot=` and `POST /api/v1/launch?id=|?slot=` — like the buttons in Payload Manager; the header
  `X-PLDMGR-Request: 1` is required; requests with foreign Origin/Referer are rejected → **we call only from our server**.
- `launch` never stops what is running; a repeated launch = a second copy → we hide "Launch" for online ones.
- Unofficial web endpoints (`/processes_list`, `/list_payloads`) are not used: no stability contract.

**Conclusion — feasible, without reading other people's catalogs.** Feasibility is limited: we cannot list
"all installed payloads" in one request — only `status?id=` for our ids. Therefore:
1. In the signature, the field `launch.pldmgr_id` (catalog id; for our/custom ones — as in the repository).
2. At start and every 10 min: `status` for all ids from the database (without refresh), TTL cache. → the tile gets
   `installed: true/false`, `update_available`.
3. Tile buttons: **Open** (there is a URL), **Launch** (offline + installed in Payload Manager; *hidden for running ones*),
   **Update** (if `update_available`), **Edit**. There is no "Stop" button.
4. After `update` the new file is not launched, and the old copy may still be running; "Launch" stays hidden while
   the tile is online. ps5-dash's own update through this API — after v1 (needs its own catalog id in the repository).
5. Payload Manager unavailable/API disabled → tiles work, the launch/update buttons are simply not shown.

Launching payloads that are not in Payload Manager (own ELF on disk/URL): in v1 — an **open question** (8.x):
technically there is a loader on :9021 (an ELF is sent to it, as Transmission does), but file access
and a trust policy are needed. Deferred.

### 3.7. Manual mode
- "Add tile": name, URL (or port — then the URL is built automatically), icon (pick from the built-in set or
  upload a PNG), probe (auto/none/custom path+substring), launch action (none / Payload Manager id).
- "Edit": the same fields for any tile; for a signature tile — only overrides on top, with a
  "Reset to defaults" button.
- "Hide": the tile is not shown, but the service stays in the registry (can be restored from the hidden list).
- Import/export of `config.json` (download/upload a file) — in case the console is reinstalled.

## 4. Architecture

### 4.1. Composition
A single ELF `ps5-dash.elf` (C11, no external libraries except libc/libkernel/libSceNet) + one short-lived
helper `ps5-dash-icon.elf` (shortcut registration), embedded in the main ELF as a blob (as in Transmission).
Processes: the main server (HTTP + scanner + health + PLDMgr client) and the helper. The helper must be a separate process:
`libSceAppInstUtil` can hang — let only it hang.

```
ps5-dash.elf
├─ web        static: index.html (+css,js) gzip, icons, built-in backgrounds — in the ELF (web_gen.h)
├─ icon       ps5-dash-icon.elf — blob in the ELF
├─ core/      POSIX core, also compiled on the host (tests)
│  ├─ http.c      mini server: listen, threads, request parsing, router, no chunked, gzip
│  ├─ api.c       REST (see 4.3), Origin/Referer check for mutations
│  ├─ sse.c       /api/v1/events: subscribers, event broadcast
│  ├─ config.c    config.json: load, migrations, atomic write (tmp+rename+fsync)
│  ├─ registry.c  merges signatures + discovered + config → tile registry
│  ├─ proclist.c  sysctl kern.proc → process names
│  ├─ scan.c      scan of known ports / full
│  ├─ probe.c     HTTP probe: connect, GET, parsing status/headers/body, timeouts
│  ├─ health.c    polling loop, state hysteresis
│  ├─ pldmgr.c    Payload Manager API client (info/status/update/launch), timeouts 30–60 s
│  ├─ json.c      minimal parser/writer (our own, no dependencies; arrays/objects/strings/numbers/bool)
│  ├─ xalloc/strbuf/log  utilities
│  └─ platform.h  PS5 vs HOST: paths, dlopen stubs, time
└─ main.c     startup: single instance, config, scan, health, shortcut (async), server
```

### 4.2. Threads and timings
| Thread | What | Period |
| --- | --- | --- |
| http | accept + request handling (several workers, up to 8) | on request |
| scanner | process list + scan of known ports | 5 s / 60 s |
| health | HTTP probes by tile priority | 5–30 s |
| pldmgr | info/status from the id cache | start + 10 min |
| icon | launch the helper and wait for the result | start, once |
| monitor | watchdog: hung threads, log rotation, rest mode (SIGCONT → restart the scan) | 10 s |

Rules: no thread blocks http; all blocking calls have a timeout; after rest mode (the payload is not
stopped — verified in Transmission) — a forced rescan.

### 4.3. REST API (v1, prefix `/api/v1`)
| Method and path | Purpose |
| --- | --- |
| `GET /api/v1/state` | The whole state in one document: tiles (state, rtt, version, actions), pldmgr, scan, settings. ETag/`If-None-Match`. |
| `GET /api/v1/events` | SSE: `state` (diff), `scan`, `log`, `toast`. Fallback — polling `state` every 5 s. |
| `POST /api/v1/scan` | `{"mode":"known"|"full"}` → 202 + progress in `scan` events. Full — by button. |
| `GET/PUT /api/v1/config` | Read/write config.json (server-side validation, schema versions). |
| `POST /api/v1/tiles` · `PATCH/DELETE /api/v1/tiles/{id}` | Manual tiles and overrides. |
| `POST /api/v1/tiles/{id}/{launch|update}` | Via Payload Manager. 503 + code if it is unavailable. |
| `POST /api/v1/background` | Upload your own image (PNG/JPEG/WebP ≤ 5 MB) to `/data/ps5-dash/backgrounds/`. |
| `DELETE /api/v1/backgrounds/{name}` | Delete your own image. |
| `GET /api/v1/export` · `POST /api/v1/import` | Download/upload config.json. |
| `GET /api/v1/diag/{version,threads,scan,log}` | Diagnostics; a report in one file (like "Prepare report" in Transmission). |
| `GET /` · `/assets/*` | Static files from the ELF (gzip, cache-control: no-cache for HTML, long cache for hashed assets). |

Security: mutations — same-origin only (Origin or Referer = Host; otherwise the header `X-PS5Dash-Request: 1`),
as in Payload Manager. This is CSRF protection, not authentication; no PIN needed (owner's decision). Access from the LAN is
allowed (a phone must be able to open the page).

### 4.4. Config and files on the console
```
/data/ps5-dash/config.json        settings + tiles + groups (atomic write, .bak backup)
/data/ps5-dash/state.json          discovered layer (port→signatureId, lastSeen), survives a restart
/data/ps5-dash/backgrounds/<file>  uploaded backgrounds
/data/ps5-dash/log/ps5-dash.log    ring log (1 MB, 3 files)
/data/ps5-dash/icon/{request,result,registered}   dialogue with the helper
/user/app/<TITLEID>/sce_sys/{param.json,icon0.png}  shortcut files (prepared by the server, registered by the helper)
```
TITLEID: format 4 letters + 5 digits (like `TRNS00001`); the agent picks the concrete ID after checking the stores' catalog
for collisions; suggest `DASH00001`. The shortcut is created **on every launch** of the payload, idempotently:
if the `registered` marker exists and param.json matches → do nothing; otherwise — the helper. The application category is
home screen (not "Media" as in Transmission; check `applicationCategoryType` on the console).
Shortcut link: `deeplinkUri = http://127.0.0.1:10000/`.

### 4.5. Static files in the ELF
`make frontend` → `web/dist/index.html` (a single file, ≤ ~300 KB) → `web_gen.h` (gzip + bytes) + icons/backgrounds
as separate gzip blobs. The build is reproducible: `tools/embed_assets.py`, only the result goes in the ELF. Backgrounds: 4–6
built-in (1920×1080, JPEG q≈80, ≤ 250 KB each; Unsplash/Pexels with an entry in CREDITS.md) + your own.

## 5. Frontend

### 5.1. Stack (minimum dependencies — old WebKit)
- Vite + TypeScript, target `['es2015','safari11']` (like Payload Manager), `vite-plugin-singlefile`.
- **Preact** (or plain TS + template strings; decided at M0 by size and convenience) — not React 19 + Tailwind:
  we need one grid and one settings form, and every dependency is a risk on the console's WebKit.
- Our own CSS: variables, a flexbox "grid" (no CSS `gap` in flex — absent in old Safari; spacing via margins),
  no `prefers-color-scheme`, no `:is()`, container queries, `aspect-ratio` is questionable.
- Polyfills: the minimum from Payload Manager's `polyfills.js` (`globalThis`, `Array.prototype.at`, `Object.hasOwn`
  etc.) — only those actually needed after the build (checked via esbuild metadata).
- i18n: our own `locales/en.json` (source) and `ru.json`, flat keys, a `t(key)` function; completeness check of the
  dictionaries in a CI script (like `tools/` in Transmission). No i18next.
- Icons: inline SVG (a sprite in JS) + PNG for signature tiles (store icons — PNG/JPEG base64; the console's WebKit
  does not render emoji fonts — we do not use emoji).
- Development: `npm run dev` against `mock-server` (Node, a REST+SSE mock with realistic states), screenshots
  at 1920×1080 and 390×844;(jsdom tests for the navigation logic and the state reducer.

### 5.2. Old WebKit — mandatory rules (from what was verified in Transmission)
1. Our own dialogs/toasts, no `alert/confirm/prompt` and no native `<select>`.
2. On the console (UA contains `PlayStation` → class `ps5-console` on `<html>`) open links in the **same window**;
   elsewhere — in a new tab.
3. Do not rely on `fetch` to other ports — only to our own origin (see the "thick" server principle).
4. Animations are short (≤ 200 ms) and can be disabled; light `transform/opacity`, no `backdrop-filter`.
5. The first render comes from a single `state` — no cascade of requests; SSE connects after rendering.
6. Every new language/browser API is checked on the console by the owner before use (M0 checklist).

### 5.3. D-pad and TV (10-foot UI)
- Focus: exactly one visible focused element (`tabindex=0`, a thick 4 px ring + scale 1.06).
- Navigation: `keydown` Arrow* → the nearest element in that direction by geometry (our own spatial-nav: candidates
  sorted by projection on the axis, then by lateral deviation); Enter/Space — action; F2 (Square) —
  tile menu (Edit/Hide/Launch/Update); Escape — back/close dialog.
- Cross (X) and Circle (O) arrive as ordinary pointer click events; Options — find out the keyCode at M0.
- Wrap-around navigation at the edges (from the last tile down — to the action/settings panel, from the first left — to the last).
- Numbers: tile ≥ 192×108 CSS px at 1080p, tile pitch 16–24 px, base font ≥ 20 px, safe area 5%.
- Layout: TV 6 columns, tablet 4, phone 2; tile order = the linear list from the config.

### 5.4. Design
Minimalism: dark base by default (light via a setting), a background picture with a darkening gradient overlay
(an overlay is acceptable, a plain background is not: the owner wants pictures), tiles — rounded cards (radius 16 px) with a large
icon, a name and a status line. The indicator is not colour only: a dot + shape (green circle / grey outline /
yellow diamond "checking"). The accent colour is a setting. No "glass" shadows, everything flat and high-contrast.

### 5.5. Tile state and actions
```
tile = { id, name, icon, url, state: online|offline|checking|unknown, rttMs, version,
         source: signature|manual|discovered, signatureId, pinned, hidden, order, groupId,
         actions: { open, launch, update, edit } }   // actions are computed by the server
```
The client only draws `actions`: "Launch" is drawn exclusively when `launch: true`, and the server sets
`launch: true` only if the tile is offline and installed in Payload Manager (decision: hide it for running ones).
An offline tile that is not pinned and has not been seen for ≥ 24 h → is moved to a collapsed "Inactive" group.

### 5.6. Settings (`#/settings`, a single page, section cards)
1. Appearance: theme (dark/light), accent, background (a grid of built-in + own + "Upload"), overlay transparency.
2. Tiles: a list with ↑ ↓ buttons (D-pad-friendly, no drag&drop), hide/show, groups, "show offline".
3. Network: port (default 10000), scan and health intervals, "Full scan 1–65535" (a button with confirmation).
4. Payload Manager: API status, version, "refresh the list of installed".
5. Home-screen shortcut: state (installed/not), "Reinstall", "Remove".
6. Language: ru/en/"as in the console" (if the system service is available, otherwise `navigator.language`).
7. System: version, "Download config", "Upload config", "Report" (diagnostics), "Restart scan".
8. About: license, THIRD_PARTY_NOTICES, CREDITS.

## 6. Data model (JSON, schema 1)

### 6.1. `signatures.json` — the built-in database (generated, committed)
```json
{
  "schema_version": 1,
  "generated": "2026-12-20T10:00:00Z",
  "sources": ["prosperostore", "pldmgr-official"],
  "signatures": [{
    "id": "ftpsrv",
    "name": {"en": "FTP Server", "ru": "FTP server (ru)"},
    "titleid": "FTPS00001",
    "category": "network",
    "homepage": "https://github.com/...",
    "icon": "icons/ftpsrv.png",
    "ports": [{"port": 2121, "proto": "tcp"}],
    "url": "http://{host}:2121/",
    "match": {
      "process": "^ftpsrv.*\\.elf$",
      "http": {"path": "/", "status": 200, "contains": "FTP", "headers": {"Server": "ftpsrv"}}
    },
    "launch": {"pldmgr_id": "ftpsrv"},
    "confidence": "high",
    "evidence": [{"kind": "source", "ref": "README.md:12", "note": "listens on 2121"}],
    "source": "prosperostore", "version": "v0.19"
  }]
}
```
Rules: `ports` is an array (a service may listen on several); `url` with `{host}` substitutes the console's address
(`127.0.0.1` in the console browser, the console's IP — on a phone); signature fields are immutable on the console.

### 6.2. `config.json` — the user layer
```json
{
  "schema_version": 1,
  "settings": {
    "port": 10000, "language": "auto", "theme": "dark", "accent": "blue",
    "background": {"kind": "builtin", "name": "aurora.jpg"},
    "scan_interval_s": 60, "health_interval_s": 5, "show_offline": true,
    "layout": {"tv": 6, "tablet": 4, "phone": 2}
  },
  "groups": [{"id": "storage", "name": {"en": "Storage", "ru": "Storage (ru)"}, "order": 1}],
  "tiles": [
    {"id": "sig:ftpsrv", "signatureId": "ftpsrv", "pinned": true, "hidden": false, "order": 2, "groupId": "storage",
     "override": {"name": null, "icon": null, "url": null, "probe": null}},
    {"id": "man:u1", "signatureId": null, "name": {"ru": "My service"}, "url": "http://127.0.0.1:8080/",
     "icon": "uploads/u1.png", "probe": {"path": "/", "status": 200, "contains": null},
     "launch": {"pldmgr_id": null}, "pinned": true, "hidden": false, "order": 9, "groupId": null}
  ],
  "backgrounds": [{"name": "uploads/u1.jpg", "source": "upload", "added": "2026-12-20"}]
}
```
`override` stores only non-NULL fields. Validation: URL only `http(s)`, port 1–65535, file size ≤ 64 KB.

### 6.3. `state.json` — the discovered layer (server-owned, not for editing)
```json
{"schema_version": 1, "ports": {"2121": {"sig": "ftpsrv", "since": "...", "lastSeen": "..."}},
 "unknown": [{"port": 9099, "since": "..."}], "pldmgr": {"enabled": true, "version": "0.6.5"}}
```

### 6.4. API responses
- `GET /api/v1/state` → `{ "version": "0.1.0", "now": 1734...,"tiles": [...6.5 tile...], "scan": {"running": false, "mode": "known", "done": 48, "total": 48, "lastRun": ...}, "pldmgr": {"available": true, "enabled": true, "version": "0.6.5"}, "shortcut": {"installed": true, "titleId": "DASH00001"}, "settings": {...} }`
- SSE event: `event: state\ndata: {"tiles": { "<id>": {patch} }}\n\n` — only changed tiles;
  `event: scan` — progress; `event: toast` — `{"level": "info|error", "code": "pldmgr_disabled"}` (a code; the text lives in the client).
- Error: `{"error": {"code": "pldmgr_disabled", "detail": "..."}}` + HTTP status. All codes are listed in `docs/API.md`.

### 6.5. Tile states (a state machine on the server)
```
unknown ──port open + probe ok──▶ online ──2 failures──▶ offline
   │ ▲                              │ 1 success
   └─┴── no probe/service not responding──┘
```
`checking` is brief (during a scan/probe). `rttMs` is the median of the last 5 measurements. `version` — if the probe
can extract it (regex on the body, field `match.version`), otherwise from Payload Manager's `status`.

## 7. Milestones M0–M5

Common conditions for each stage: host tests green (`make test` in Docker and on macOS), the Docker build produces an ELF,
the owner's checklist on firmware 12.60 passed. Estimates are agent working days, not counting the owner's verification wait.

### M0 — Skeleton and console spikes (3–4 days) — **the main risk-removal stage**
- Repo: `build/{Dockerfile,build.sh}` based on Leonida (SDK v0.50 + sha256), `Makefile`, `src/` skeleton,
  `web/` (Vite+TS), `tools/embed_assets.py`, LICENSE (GPL-3.0-or-later), README, `.gitignore`.
- The ELF serves "hello" on :10000; the core compiles on the host, 1-2 unit tests.
- Spikes (per checklist item): (a) `sysctl` kern.proc returns payload process names; (b) an attempt at
  `sysctl net.inet.tcp.pcblist` — if it works, level B becomes free (all listening ports at once);
  (c) SSE in the PS5 browser survives and updates a tile; (d) D-pad/F2/Options key codes; (e) flex grid, CSS variables,
  `border-radius`, `object-fit` render; (f) registering a shortcut with `deeplinkUri` on the home screen and opening the
  page from the shortcut; (g) Payload Manager: `info`/`status` from our server go through.
- Acceptance: the owner confirms each item; the result of (b) determines the scan architecture; the list of non-working
  CSS/JS features is recorded in `docs/WEBKIT.md`.

### M1 — Server core + minimal UI (5–6 days)
- http/api/config/json/sse; REST from 4.3 except launch/update/scan full; manual tiles; atomic config; log.
- UI: tile grid from `state`, SSE, an "Add/Edit" dialog, own dialogs, D-pad navigation, i18n ru/en.
- Tests: host units (config migrations, JSON, router, CSRF check) + jsdom (spatial-nav, state reducer).
- Checklist: add a tile from a phone and from the console; restart the payload — tiles are in place; the offline/online
  indicator switches after another payload is stopped.

### M2 — Discovery + shortcut (5–7 days)
- proclist, scan (known ports), probe, health with hysteresis; state.json; a starter database of 15–20 signatures by hand.
- Registry: auto tiles, pinned, "Unknown service :port" with signature selection, hiding.
- Shortcut: helper + icon (any temporary one), creation at launch, idempotency, a collision-free TITLEID.
- Acceptance: 3–5 real payloads (Transmission 9091, BFpilot 5905, FTP 2121, web file manager 8888, Payload
  Manager 8084) are recognised automatically; the status is correct on start/stop; the home-screen shortcut opens dash.

### M3a — Signature pipeline from the stores (4–6 days, **in parallel** with M2/M4, a separate worktree)
- `tools/catalog-scan/` per DECISIONS.md: ingest of ProsperoStore (+ index.json) and Payload Manager's payloads.json,
  a "has a network service" filter, scripts without an LLM over the sources (README, tree, grep for ports), the artifact only
  as a fallback (sha256, unpacked outside the repo), LLM shards for ambiguous cases, a cache by titleid+version+sha256,
  GitHub rate limit. Output: `signatures.src.json` + `signatures.json` + `signatures.low-confidence.md`.
- A host test "probe against a mock" for each signature with evidence.
- Acceptance: ≥ 40 entries high/medium; the owner reviews 10 random low ones → promotion/removal.

### M4 — Integrations and customisation (5–6 days)
- pldmgr.c: info/status cache, launch, update; buttons driven by `actions`.
- Settings: theme/accent/background (built-in + upload), order/groups, port, intervals, full scan by button
  with progress, "as in the console" language (syssvc via dlopen, only if M0 confirmed it).
- Built-in backgrounds (4–6, CREDITS.md), light theme.
- Acceptance: "Launch" appears only for an offline and installed one; after launch it is hidden; "Update"
  works; changing the background from a phone; a full scan does not hang the page and does not load the console.

### M5 — Polish and release 0.1.0 (3–4 days)
- Rest mode: rescan after wake-up, SSE reconnect; one payload — one copy (a new copy stops the
  old one, then opens the port); hung-thread watchdog; diagnostics report.
- Performance: first render ≤ 300 ms on the console, scan of known ports ≤ 3 s, health of 20 tiles ≤ 1 s.
- README (ru/en), CREDITS, THIRD_PARTY_NOTICES, CHANGELOG; mock-data check; the owner's final checklist.

### Parallelisation (git worktree, shared object database)
| Worktree | Branch | Contents | When |
| --- | --- | --- | --- |
| main | `main` | build, C core (M0→M1→M2), merges | always |
| `wt-ui` | `feat/ui` | `web/`, mock server, jsdom tests, i18n | after M0 until M5 |
| `wt-signatures` | `feat/catalog-scan` | `tools/catalog-scan/`, `signatures.*`, pipeline docs | after M0 |
| `wt-icon` | `feat/shortcut` | helper, icon.cc-like code, TITLEID | M2 |
| `wt-pldmgr` | `feat/pldmgr` | pldmgr.c + tests with a mock API server | M4 |

The contract between branches is `docs/API.md` and the JSON schema (6.x): only `main` changes them, branches catch up by rebase.
Merging is local (`git merge --no-ff` or ff); build and unit tests before every merge.

### 7.1. Consolidated manual owner checklist (firmware 12.60)
| Stage | What to check by hand | Time |
| --- | --- | --- |
| M0 | 7 spikes (a–g): each "works / doesn't work" in one line; a screenshot of the grid from the console | 30 min |
| M1 | Open from the console, phone, PC; add/edit/delete a tile; restart the payload — everything in place; D-pad walks over all tiles and into settings | 30 min |
| M2 | Launch 3–5 payloads → tiles appear on their own and are online; stop → offline; the home-screen shortcut is created at launch and opens dash; a restart does not duplicate the shortcut | 40 min |
| M3a | 10 random low-confidence entries: confirm/refute the port and probe | 40 min |
| M4 | "Launch" on an offline tile launches it and disappears; "Update" updates; changing background/language/theme; a full scan finishes and shows the result; Payload Manager API off → no buttons, no errors | 40 min |
| M5 | Rest mode → woke up, statuses fresh; two payload launches in a row — one copy; the page opens quickly; the report downloads | 30 min |

In total roughly 25–33 agent working days + ~3.5 hours of owner verification. The critical path is
M0 (spikes) → M2 (discovery); the M3a pipeline and the UI run in parallel and do not block the release.

## 8. Risks and open questions

### Risks
| # | Risk | Probability | Impact | Mitigation |
| --- | --- | --- | --- | --- |
| R1 | The console's old WebKit can't handle the chosen stack (Preact/Vite build, CSS features) | medium | high | target es2015/safari11, minimum dependencies, spike M0(d,e), a list of what doesn't work in `docs/WEBKIT.md`, jsdom + real screenshots |
| R2 | `sysctl net.inet.tcp.pcblist` is forbidden/hangs | high | low | only a scan of known ports (already the owner's decision); the call runs in a separate thread with a timeout and a skip file |
| R3 | Shortcut: system hang when loading libSceAppInstUtil (wrong NEEDED order) | medium | high | helper code one-to-one from Transmission (Ipmi before AppInstUtil, a separate thread, timeout, self-terminate), the registered marker |
| R4 | Without a jailbreak the home-screen shortcut leads to a dead page | high | low | expected behaviour; state it in the README; the autoloader solves it; a placeholder page is impossible without the payload |
| R5 | A double copy of the payload after a repeated launch/update | medium | medium | the new copy stops the same-named process before opening the port (as Payload Manager does for itself) |
| R6 | Payload Manager API is disabled or unavailable | medium | low | degradation: tiles and statuses work, launch buttons are hidden |
| R7 | False-positive signatures (two services on one port, identical headers) | medium | medium | at least 2 conditions, "Unknown :port" instead of guessing, confidence + evidence, manual selection |
| R8 | Scan/health load the console or the network stack | low | medium | known ports only, parallelism 16, timeout 250 ms, frequency 60 s; full — by button |
| R9 | Port 10000 is taken | low | low | a port setting; at start — "first free" recorded in state and shown in the UI (like settings_port in Transmission) |
| R10 | The config is corrupted (power loss) | low | medium | atomic write tmp+rename+fsync, .bak, on corruption — built-in values + a message |
| R11 | SDK v0.50 changes imports/libc behaviour | low | medium | pin the version and sha256, import check (`allowed-imports` as in Transmission), build only in Docker |
| R12 | Licence claims over the carried-over code and images | low | medium | GPL-compatible sources, provenance headers, THIRD_PARTY_NOTICES, CREDITS for backgrounds |

### Open questions (for the owner)
1. TITLEID for the shortcut: suggest `DASH00001`; check collisions with the stores' catalog — confirm?
2. Shortcut category: home screen (not "Media")? If the system only allows "Media" — is that acceptable?
3. Launching payloads outside Payload Manager (own ELF by path/URL via the :9021 loader) — in v1 or later?
4. Full scan: by a button in settings or as a separate item on the main page? Should ports found without a signature
   be shown as "Unknown service" or hidden?
5. Show service versions on the tile (if extraction succeeded) or only in the menu?
6. Light theme: needed in v1 or is dark enough?
7. Auto language selection from the console language (needs syssvc/dlopen, hang risk) — or is `navigator.language` enough?
8. Store icons (PNG base64 from `icons.json`) in the ELF (size growth) or only the built-in SVG set?
9. LAN access without a PIN is confirmed by the decision; restrict mutations (launch/settings) to the console's localhost only?

## 9. Repo principles

- **Local development until the first release** (owner's decision): the repository `~/ps5-dash`, no GitHub remote,
  PRs and CI until the owner decides otherwise. Work is branches in git worktrees, local merges into `main`.
- **Once a remote appears:** one logical group = one PR, always on `main` (do not stack); if a stack
  is unavoidable — re-point the top PR to `main` after the bottom one is merged and check `git log origin/main`.
- **Conventional Commits** (`feat:`, `fix:`, `docs:`, `build:`, `chore:`; `feat!`/`BREAKING CHANGE` — major).
  Do not edit the version by hand: the release workflow computes it from commits.
- **Author and committer of all commits: `xyzroe <i@xyzroe.cc>`** (global git config; never set
  per-repo user.name/email). Check after a commit: `git log -1 --format='%an <%ae> | %cn <%ce>'`.
  GitHub squash-merge — with `--author-email i@xyzroe.cc`.
- **GitHub Actions** (when they appear): only fresh major versions of actions (check `gh api repos/actions/<name>/releases/latest`),
  no Node 20-deprecated versions; after the first run look at the annotations.
- **What we commit and what we don't:** we commit sources, `web/dist` only as a build artifact of the ELF (decide: keep in git or
  rebuild in Docker — we recommend rebuilding, `dist/` in .gitignore), `signatures.json` and `signatures.src.json` —
  we commit; downloaded store artifacts, the LLM cache, logs — no. Never `git add -A`/`.` — only named files.
- **Build:** Docker only (`build/build.sh`), the SDK is pinned by version and sha256; a macOS build is not guaranteed.
  Host tests (`make test`) — in the container and locally.
- **License:** GPL-3.0-or-later; a LICENSE file + headers in the sources; `THIRD_PARTY_NOTICES.md` + `CREDITS.md`.
- **Testing on the console:** agents do not need a test console — the owner tests by himself using the checklists (7.1);
  the agent hands over the ELF (path/sha256) and a list of steps. The target firmware is 12.60.
- **Documentation:** `README.md` (ru/en), `docs/API.md` (contract), `docs/WEBKIT.md` (what works in the PS5 browser),
  `docs/DECISIONS.md` (decisions), `CHANGELOG.md`. The plan (`docs/PLAN*.md`) is updated as milestones are passed.
- **Data safety:** do not read/write `/data/pldmgr/` and `ps5_autoloader/`; other people's catalogs only through their API.




