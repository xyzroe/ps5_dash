# ps5-dash

Dashboard payload for PS5: tiles for all web services on the console with online/offline status.
Work in progress (stage M1: server + minimal UI; M0 probe still built), see [docs/PLAN.md](docs/PLAN.md) and [docs/DECISIONS.md](docs/DECISIONS.md).
License: GPL-3.0-or-later ([LICENSE](LICENSE)).

## Build

| Command | What |
|---|---|
| `cd web && npm ci` | once: dev tools for the UI (esbuild, typescript, jsdom; dev-only, nothing ships) |
| `make test` | C unit tests (`tests/test_core.c`, `tests/test_m1.c`: parser fuzz, CSRF, config, health, 50 parallel requests), smoke tests of the host servers (`tests/smoke.sh`, `tests/m1-api.sh`), UI tests (node:test + jsdom + mock), `tools/i18n-check.mjs` |
| `make host` | `build/host/ps5-dash` (the dashboard on your machine, data in `./run-data`, `PS5DASH_PORT=10000`) and `build/host/ps5-dash-probe` |
| `node web/test/mock-server.mjs --port 3000` | mock REST/SSE API serving `web/dist` (`make web`), scenarios `normal|flaky|empty` |
| `build/build.sh` | Docker build of `build/ps5-dash.elf` and `build/ps5-dash-probe.elf` + `scripts/check-imports.sh` + sha256 |

The image (`build/Dockerfile`, Ubuntu 26.04, clang-18) pins the PS5 Payload SDK tag and its sha256
(v0.50 as of 2026-12-19; check `gh api repos/ps5-payload-dev/sdk/releases/latest` before bumping).
`scripts/check-imports.sh` fails on any import outside `scripts/allowed-imports.txt` (console-verified list from
Transmission-PS5) and on NEEDED libraries beyond libkernel/libc/libpthread/libSceNet: other system libraries
(AppInstUtil, SystemService, UserService) are loaded and resolved at run time with `kernel_dynlib_*`.

## Layout

```
src/main.c        entry: config, registry, health thread, API; single instance on port 10000 (fallback 10001-10009)
src/core/         POSIX core, builds on host and PS5: http (parser, router, CSRF, server), json + jsonp, log, task,
                  api (REST /api/v1, docs/API.md), config (config.json), registry, health, sse, static
                  (call with timeout in its own thread), netclient, instance (lock port), report, platform.h
src/ps5/          PS5 platform layer (process list, sockets, pcblist, language, home-screen tile)
src/probe/        M0 probe: /probe page, spike runner, SSE, report (only in ps5-dash-probe.elf)
web/              UI: src/*.ts + style.css, locales/{en,ru}.json, index.html -> web/dist (esbuild) -> embedded by
                  tools/embed_web.py (gzip + ETag); hello.html, probe/index.html for the probe ELF
assets/icon0.png  temporary 512x512 tile icon
```

## Single instance

The ELF binds port 10000. If an older ps5-dash holds it (`GET /api/v1/info` answers with `"app":"ps5-dash…"`),
the new copy sends `POST /api/v1/shutdown` and takes the port over; if a foreign service holds it, the first free
port of 10001–10009 is used and shown in the notification and in `/api/v1/info`.

## Probe (M0)

Load `build/ps5-dash-probe.elf`, open `http://127.0.0.1:10000/probe` on the console (or `http://<ps5-ip>:10000/probe`
on a phone), press "Запустить всё", go through S4/S6, then "Скачать отчёт". The report is also written to
`/data/ps5-dash/probe-report.json`. Owner steps: [docs/M0-CHECKLIST.md](docs/M0-CHECKLIST.md).

Why the probe page is plain ES5 JavaScript (not TypeScript + esbuild like the real UI, plan §5.1): it is a feature
detector, so it must run on a browser that may lack fetch, Promise, arrow functions or CSS grid, and it has no build
step to break. The dashboard UI from M1 on is TypeScript bundled by esbuild (`--target=safari11`); the probe page is
not migrated, it is retired after M0.
