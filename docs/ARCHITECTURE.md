# Architecture

ps5-dash is one ELF payload (`ps5-dash.elf`) with an embedded HTTP server and an embedded web UI. The same C core
builds for the host (`make host`, used by all tests) and for the PS5 (payload SDK, `build/build.sh`). Owner
decisions override everything here: [DECISIONS.md](DECISIONS.md). The REST contract is [API.md](API.md).

```
 PS5 browser / phone ──HTTP+SSE──► http (router, CSRF) ──► api ──► registry ◄── config.json (user edits)
                                                           │          ▲  ▲
                                   static (embedded UI) ◄──┤          │  └── discovery (A process names, B ports, C probe)
                                   media / fspick ◄────────┤          └───── health (checks + lifecycle phase)
                                   hwstat (PS5 status) ◄───┤   life + pstop (launch/stop) ──► pldmgr ──► Payload Manager :8084
                                   shortcut, instance      └── sse (events ring)
```

## Server modules (`src/core/`)
| Module | Role |
|---|---|
| `http`, `static`, `sse` | request parser and router (worker threads), CSRF check on writes (`X-PS5Dash-Request: 1` or same Origin), embedded gzip assets with ETag; SSE ring with heartbeat and `resync` |
| `api` (+ `api_disc.inc`, `api_life.inc`) | REST `/api/v1`: state, settings, config, tiles, layout, scan, launch/stop, diag, media, shortcut |
| `config` | `config.json` model, validation, migrations (schema ≤ 2), atomic save with backup; stores only user edits of found services |
| `registry` | merges layers (manual tiles, signature tiles, discovery) into runtime tiles; owns health entries and the state revision (ETag) |
| `discovery`, `scan`, `svcprobe`, `minire` | level A: process names every 5 s; level B: quick scan of known ports at start, every `scan_interval_s` and on request, full 1–65535 only on request; level C: probe + signature match. Results persist in `<data>/state.json` and become `sig:<id>` / `unk:<port>` tiles |
| `health` | HTTP check on the console interface address (never loopback): online every `health_interval_s`, offline every 10 s, one retry before offline; during a lifecycle phase fast checks without hysteresis |
| `life`, `pstop` | lifecycle: launch → `starting` → `online`/`failed` (60 s, process gone or PM error, `stateReason`), stop → `stopping` → `offline`; watches the process list (also for starts from outside); stop ends the signature's process itself with guards (never itself, elfldr, Payload Manager, system processes) |
| `pldmgr` | Payload Manager client on `<console-ip>:8084` (`X-PLDMGR-Request: 1`, no Origin): info, status, catalog, icon cache, launch tasks |
| `hwstat` (+ `src/ps5/hwstat_ps5.c`, `hwsysctl`, `hwdec`) | PS5 status: one worker reads sensors only while someone looks (SSE `?hw=1` or `GET hw` in the last 10 s); sensors that crash/hang are switched off (`hw-skip.txt`) until `POST hw/reset` |
| `media`, `fspick` | built-in SVG patterns, uploaded icons/backgrounds (validated by content), file picker on the console's disks |
| `shortcut` (+ `src/ps5/shortcut.c`) | home-screen shortcut `DASH10000` with `deeplinkUri = http://<interface ip>:<port>/`, created at every start in its own thread |
| `instance` | single instance on port 10000: older copies quit (by process name, then `POST shutdown`); a foreign holder → 10001–10009, moves back later |
| `netif`, `netclient`, `log`, `task`, `report` | interface address, outgoing HTTP with timeouts, log file `<data>/log/ps5-dash.log`, background tasks, diag report |

Safety rules that cut across modules: only the console's own interface address is used (no 127.0.0.1, no other
LAN hosts); port 9049 is never connected to on any path (it stops LiveShell, `probe_port_is_never`); elfldr ports
9020/9021 get a bare connect only; no identifiers (serials, MAC, IP) in the PS5 status output.

## Web UI (`web/`)
TypeScript without a framework, bundled by esbuild for Safari 11 (the PS5 browser) and embedded by
`tools/embed_web.py`. `store.ts` keeps `GET state` and applies SSE events; `views.ts`/`app.ts` render tiles, groups
and settings; `nav.ts` gives D-pad/gamepad spatial navigation; `status.ts` is the PS5 status page; `pm.ts`,
`custom.ts`, `picker.ts`, `dialog.ts` handle Payload Manager, tile editing, the disk picker and dialogs; `i18n.ts`
with `locales/{en,ru}.json`. Tests: `web/test/*.test.mjs` (jsdom) against `web/test/mock-server.mjs`.

## Data on the console (`/data/ps5-dash/`)
`config.json` (+ backup), `state.json` (found services), `log/ps5-dash.log`, `cache/icons/` (PM icons), uploads,
`hw-skip.txt` / `hw-inflight.txt` (sensor guard), `probe-report.json` (probe ELF only).
