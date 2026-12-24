# ps5-dash

<div align="center">

<img src="assets/banner.svg" alt="PS5 Dash" width="100%">

<a href="https://github.com/xyzroe/ps5_dash/releases"><img src="https://img.shields.io/github/v/release/xyzroe/ps5_dash" alt="GitHub version"></img></a>
<a href="https://github.com/xyzroe/ps5_dash/actions/workflows/release.yml"><img src="https://img.shields.io/github/actions/workflow/status/xyzroe/ps5_dash/release.yml?label=build" alt="Build"></img></a>
<a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-orange" alt="License"></img></a>
<a href="#-install"><img src="https://img.shields.io/badge/platform-PS5-blue" alt="Platform"></img></a>
<a href="https://github.com/xyzroe/ps5_dash/issues"><img src="https://img.shields.io/github/issues/xyzroe/ps5_dash" alt="GitHub Issues"></img></a>

**Dashboard payload for the PS5: one page with a live tile for every web service on the console.**

</div>

## 📖 About

<img src="assets/icon.svg" alt="ps5-dash icon" width="96" align="right">

The icon is a lighthouse: a console's network *ports* are its harbour, and ps5-dash is the beacon that sweeps them
and lights up every service it finds (green online, red offline).

A tile for every web service running on the console (homebrew payloads such as Transmission, LiveShell, Kraken Mount,
Web File Manager, Payload Manager, ...) with live online/offline status, launch/stop through Payload Manager and a
"PS5 status" page with temperatures, fan, power, clocks, CPU, memory and storage. Open it in the PS5 browser
(home-screen shortcut) or on a phone. Works on the firmwares supported by the ps5-payload-sdk it is built with (v0.50: 1.00 to 14.22, kernel offset tables in `crt/kernel.c`); tested on 12.60 (FAT console). License: GPL-3.0-or-later ([LICENSE](LICENSE)).

<div align="center"><img src="assets/screenshot-status.png" alt="PS5 status page" width="720"></div>

## 🚀 Quick start

1. Send `ps5-dash.elf` to the ELF loader: `nc -q0 <ps5-ip> 9021 < ps5-dash.elf` (or install via Payload Manager, see [Install](#-install)).
2. Open `http://<ps5-ip>:10000/` in the PS5 browser or on your phone.
3. Pin it to the home screen from Settings.

## ⭐ Features

- 🔍 **Discovery**: services on the console itself (never other LAN hosts, never 127.0.0.1) are found by process name,
  listening ports and a probe of each port, matched against a signature base built from homebrew stores
  (`data/signatures.src.json`, `tools/catalog-scan/`). Unrecognised services sit in a collapsed "Unrecognised" group.
- 🧩 **One tile model**: found and hand-added tiles look and behave the same (icon, name, status, Launch/Stop, More:
  open, edit, move, hide or delete). Edits store only the changed fields; hidden tiles come back in Settings.
  Child pages of a service (e.g. Transmission `:9092`) are link buttons on its tile (`tile.links`).
- ▶️ **Lifecycle**: Launch/Stop via Payload Manager and process signals; tiles show starting → online | failed and
  stopping → offline, also for payloads started from outside. Payload Manager and elfldr can never be stopped.
- 📊 **PS5 status**: live hardware values over SSE, read only while the page is open; can be switched off.
- 🎨 **Personalisation**: themes, accent and header colour, tile size and opacity, SVG patterns or own background
  (picked on the console's disks or uploaded from a phone), own icons, groups and order, en/ru UI.
- 🛡 **Safe by design**: port 9049 is never connected to (it would stop LiveShell); elfldr ports only get a bare
  connect; a CSRF header guards every write; config with atomic save, backup and export/import.

Ports: the dashboard listens on **10000** (a foreign service on 10000 → first free of 10001–10009, shown in a
notice). Payload Manager is reached at `<console-ip>:8084`. Installation and releases: see the "Installation"
section (release setup). Owner test steps: [docs/CONSOLE-CHECKLIST.md](docs/CONSOLE-CHECKLIST.md).

## 📚 Docs

[architecture](docs/ARCHITECTURE.md) · [REST API](docs/API.md) (schemas in [docs/schemas/](docs/schemas/)) ·
[troubleshooting](docs/TROUBLESHOOTING.md) · [owner decisions](docs/DECISIONS.md) · [credits](CREDITS.md) ·
[third-party notices](THIRD_PARTY_NOTICES.md) · [old plans and checklists](docs/archive/).

## 📦 Install

**Payload Manager** ([itsPLK/ps5-payload-manager](https://github.com/itsPLK/ps5-payload-manager)): add a custom
repository with the catalog URL `https://github.com/xyzroe/ps5_dash/releases/latest/download/payloads.json`
(Sources → add custom repository), then install payload `ps5-dash`. Updates show up in Payload Manager after each
release (version + sha256 checksum from the catalog).

**Manually:** download `ps5-dash.elf` from [Releases](https://github.com/xyzroe/ps5_dash/releases) (check
`SHA256SUMS`) and send it to the ELF loader on port 9021, e.g. `nc -q0 <ps5-ip> 9021 < ps5-dash.elf`.
Open `http://<ps5-ip>:10000/`. **Update:** send the new ELF the same way; it takes port 10000 over from the running
copy (see *Single instance*).

Releases are made by `.github/workflows/release.yml` on every push to `main`: tests, Docker build, version from
commit messages (`feat:` minor, `fix:` patch, `feat!:`/`BREAKING CHANGE` major), tag `vX.Y.Z`, assets
`ps5-dash.elf`, `ps5-dash-probe.elf`, `SHA256SUMS`, `payloads.json`, `icons.json` (`scripts/gen-payloads-json.mjs`).

## 🛠 Build

| Command | What |
|---|---|
| `cd web && npm ci` | once: dev tools for the UI (esbuild, typescript, jsdom; dev-only, nothing ships) |
| `make test` | C unit tests (`tests/test_*.c`), end-to-end tests of the host server (`tests/*-api.sh`, mock Payload Manager `tests/mock_pm.py`, state/hw JSON validated against `docs/schemas/`), UI tests (node:test + jsdom + mock), `tools/credits-check.py`, `tools/i18n-check.mjs` |
| `make host` | `build/host/ps5-dash` (the dashboard on your machine, data in `./run-data`, `PS5DASH_PORT=10000`) and `build/host/ps5-dash-probe` |
| `node web/test/mock-server.mjs --port 3000` | mock REST/SSE API serving `web/dist` (`make web`), scenarios `normal|flaky|empty` |
| `build/build.sh` | Docker build of `build/ps5-dash.elf` and `build/ps5-dash-probe.elf` + `scripts/check-imports.sh` + sha256 |

The image (`build/Dockerfile`, Ubuntu 26.04, clang-18) pins the PS5 Payload SDK tag and its sha256
(v0.50 as of 2026-12-19; check `gh api repos/ps5-payload-dev/sdk/releases/latest` before bumping).
`scripts/check-imports.sh` fails on any import outside `scripts/allowed-imports.txt` (console-verified list from
Transmission-PS5) and on NEEDED libraries beyond libkernel/libc/libpthread/libSceNet: other system libraries
(AppInstUtil, SystemService, UserService) are loaded and resolved at run time with `kernel_dynlib_*`.

## 🗂 Layout

```
src/main.c        entry: config, registry, health, discovery, API; single instance on port 10000 (fallback 10001-10009)
src/core/         POSIX core, builds on host and PS5 (see docs/ARCHITECTURE.md): http, json/jsonp, api (+ api_disc.inc,
                  api_life.inc), config, registry, health, discovery (scan, svcprobe, minire), life + pstop, pldmgr,
                  hwstat, media, fspick, shortcut, sse, static, instance, netif, netclient, log, task, report
src/ps5/          PS5 platform layer (processes, sockets, language, home-screen shortcut, hardware sensors)
src/probe/        hardware/feature probe: /probe page, spikes, hw readers (only in ps5-dash-probe.elf)
web/              UI: src/*.ts + style.css, locales/{en,ru}.json, index.html -> web/dist (esbuild) -> embedded by
                  tools/embed_web.py (gzip + ETag); web/test: node:test + jsdom + mock-server.mjs
data/             signature base (signatures.src.json -> embedded signatures.json)
tests/            C unit tests, host end-to-end scripts, mock Payload Manager, schema validators
tools/            embedding, catalog-scan pipeline, credits and i18n checks
docs/             API, schemas, architecture, troubleshooting, console checklist, decisions; archive/ = history
```

## 1️⃣ Single instance

The ELF binds port 10000. If an older ps5-dash holds it (`GET /api/v1/info` answers with `"app":"ps5-dash…"`),
the new copy sends `POST /api/v1/shutdown` and takes the port over; if a foreign service holds it, the first free
port of 10001–10009 is used and shown in the notification and in `/api/v1/info`.

## 🔬 Probe

`build/ps5-dash-probe.elf` is a separate test build for checking hardware readers and console features: load it,
open `http://<ps5-ip>:10000/probe`, run the items and download the report (also written to
`/data/ps5-dash/probe-report.json`). The probe page is plain ES5 JavaScript on purpose (a feature detector must run
where fetch/Promise/grid may be missing); the dashboard UI is TypeScript bundled by esbuild (`--target=safari11`).
The original M0 steps are in [docs/archive/M0-CHECKLIST.md](docs/archive/M0-CHECKLIST.md).
