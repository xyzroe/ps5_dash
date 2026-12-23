# Owner decisions on open questions (2026-12-19)

1. Default port: **10000**.
2. Scanning: by a list of known ports. Build the initial list as follows: scan the PS5 software catalogs (local projects/releases), then study their repositories (ports, signatures). After that the list is extended manually. A full 1–65535 scan only on a separate command.
3. We scan only the console itself (LAN devices are not needed).
4. Payload Manager: tiles with buttons (launch/update, etc.), not just a display of versions.
5. Icon/shortcut on the PS5 home screen — yes in v1. Use any temporary icon.
6. Required services in the signature database — see item 2 (compiled from the results of the study).
7. No PIN is needed to change settings.
8. License: GPL (GPL-3.0-or-later).
9. Agents do not need a test console: the owner tests personally (like other apps/SDKs). Target firmware: **12.60**.
10. Multilingual: build in the mechanism; for now ru + en.
11. Background: upload your own picture + built-in options (not just gradients — proper pictures/patterns).

## Clarification to item 2 (2026-12-19): the source of the initial signature database is STORES
Not local catalogs, but PS5 app catalogs. First example: https://github.com/darkxex/ps5-homebrew-catalog (ProsperoStore, ~309 `apps/<TITLEID>.json` entries: source_repo, artifact_url, sha256, category, description; aggregate: https://prosperostore.net/api/v1/index.json). Sources are pluggable (other stores, Payload Manager's payloads.json, local ~/ps5work as a supplement).

The `tools/catalog-scan/` pipeline (run by an agent/CI, not the console), stage M3a:
- A. Ingest: catalog + index.json; filter by kind/category/description — we need apps with a network service; the rest (without a network service) are discarded — no separate list is kept (ps5-dash is not a Payload Manager).
- B. Scripts without an LLM: README, tree, topics (gh); download the artifact (sha256 check, unpack into a temporary directory outside the repo); grep the sources and `strings` of the binaries for ports (bind/listen/htons/`:\d{4,5}`/`http://`/README "port"), sce_sys/param.json; output — evidence JSONL (app, port, protocol, file:line, confidence).
- C. LLM only for ambiguous cases: shards of 15–20 entries, cheap models in parallel (collect=true + outputSchema), then conflict resolution -> `signatures.json` (id, name, ports, probe{path,expect}, icon, confidence, evidence, source, titleid, version).
- D. Cache/incrementality by titleid+version+sha256; GitHub rate limiting (token github-pat/gh), retries; artifacts are not committed.
- E. The low-confidence list goes to the owner for a check on 12.60.

## Answers to the second batch of questions (2026-12-19)
1. Stores: we plug in the ones the agent finds during the study (ProsperoStore is the first). Scanning: **sources take priority**; binaries/artifacts only as a fallback when there are no sources.
2. Title ID for the shortcut: the agent invents it after studying the stores (format/used IDs; no collisions with the catalog).
3. Background pictures: Unsplash/Pexels are acceptable (licenses and sources in CREDITS.md). Temporary icon — any.
4. "Launch" on an already running tile — **hide**.
5. The home-screen shortcut is **created when the payload is launched**.

## Development process
- Until the first release, development is **local**: local repository ~/ps5-dash, no GitHub remote/PR/CI until the owner decides.
- Docker build, as for Leonida: `~/ps5work/leonida-enhanced-edition/build/{Dockerfile,build.sh}` (image tagged by the Dockerfile hash, checkout mounted at /src, `make` inside the container). Taken as the basis.
- SDK: the **latest** ps5-payload-sdk (as of 2026-12-19 — v0.50, released 2026-11-19; Leonida's Dockerfile has v0.42 — outdated). Pin the version and sha256 in the Dockerfile; before building, check `gh api repos/ps5-payload-dev/sdk/releases/latest`.

## Answers on plan v3 (2026-12-19)
1. Shortcut ID DASH10000 — yes. 2. Hide unknown ports by default — yes. 3. Launching an ELF via elfldr :9021 is out of v1 — yes. 4. M0 format (probe ELF + /probe + JSON report) — yes.
Frontend without a framework (TS + esbuild). The shortcut is created inside the process (S6 decides whether a helper is needed). Implementation has started; Opus agents, the account is chosen by free limits before each launch.

## Service address (2026-12-20, owner)
We use 127.0.0.1/loopback nowhere (not for health, not for scan/probe, not for tile links, not for the shortcut's deeplinkUri, not for the Payload Manager client). Only the address of the console's network interface (LAN IP); loopback is only an emergency fallback for "no network". The UI shows links from the server's `host_ip`. Reason: a service may listen only on the interface, and all other PS5 apps do it that way.

## After the M4 console test (2026-12-20, owner)
Remove the built-in background photos entirely (replaces item 3 above regarding photos); what remains are SVG patterns (with scale), "own
file" (chosen on the console's drives via the server + upload from a phone) and a color. Add a header text color
(auto by contrast / swatches / HEX). Details: docs/archive/M4-NOTES.md.

## Console check status (2026-12-20, owner)
- S5 SSE: 15 minutes without problems (189170e) — PASS. The long-running test continues.
- Rest mode: NOT checked (the console did not come out of rest mode; it happens) — repeat later; belongs to M5 (rest mode, watchdog).
- S2 (process sockets) FAIL, S7 removed, shortcut and single-instance (189170e) — PASS.

## Two parallel tracks (2026-12-21, owner)
They run in parallel within one project: (1) dashboard development (ps5-dash.elf), (2) a test probe build (ps5-dash-probe.elf) for checking hardware/techniques BEFORE they are integrated. Do not send both files together by default — send only the one that changed/is needed for the current test. Hardware diagnostics: the reference is https://github.com/corgan2222/ps-export-bridge — everything it reads, we read too, plus more.

## Unified tile model (2026-12-22, owner, test 0fbfc54)
- The notion of "pin" is REMOVED from the UI: every discovered service is a regular tile, and ALL tiles (found automatically, found by full scan, manual) have the same actions: Open, Launch/Stop (if a link to Payload Manager or a process is known), Edit, Hide (manual ones — Delete). The Payload Manager icon for everyone who has a link, immediately, without "pinning".
- Recognized services in the main grid; unrecognized ones in a separate collapsed group, same actions.
- Hidden tiles are restored in settings.
- The name of a discovered service does not change when an edit is saved if the user did not change it (the override stores only the changed fields).
- Response latency (rtt/"ms") is not shown and not passed to the UI.
- Footer: "Created with ❤️ by xyzroe © 2026 GPL-3.0" and a link to GitHub (without README).
- Payload Manager update-check cards/buttons are not needed.
- Agents: Opus 5.6 (anthropic/claude-opus-5-6), account by free limits; parallel ones on different accounts.

## Outcome of ux4 / recog4 / life4 / hwstat (2026-12-22, in main 436f842)
- **No pin**: "pin/unpin" was removed from the UI, API and config; old pinned tiles load without loss
  as regular ones. Discovered and manually added tiles are one model.
- **One tile format**: icon, name, status, "Launch"/"Stop" and "More" (Open, Edit, Move,
  Hide or Delete). Unrecognized ones — a collapsed group at the bottom, same actions.
- ~~**links**~~ (replaced by recog5, 2026-12-23): **every port is its own tile**. `tile.links` and link buttons were removed.
  The signature's first port is `sig:<id>`, the others `sig:<id>:<port>` with their own name ("Transmission — Settings"),
  health, `pm_id` and **their own process** for stop/status (`ports[].process`; Transmission: 9091 = `transmission_d.elf`,
  9092 = `Transmission.elf`). A manual tile with a placeholder name ("Service :port") gets the signature's name,
  icon and `pm_id` after recognition; one tile per port (a discovered one does not duplicate a saved one).
- **Kraken Mount** (recog5): `/` is always gzip, the header is not read; it is recognized by `/kraken.appcache`
  (`CACHE MANIFEST`), `pm_id` = `kraken-mount` (the payloads.json of its releases).
- **We do not touch port 9049**: neither scan, probe, health, links nor manual tiles connect to 9049
  (connecting stops LiveShell); the LiveShell tile leads to `:9050`.
- **Lifecycle**: launch → "Starting…" → "Available" | "Failed to start" (`stateReason`, 60 s); stop →
  "Stopping…" → "Unavailable". A launch from outside (from Payload Manager) is tracked via processes. Payload Manager
  and elfldr are never stopped.
- **"PS5 Status" page**: sensors are read only while the page is open; no identifiers and no history;
  it is disabled in Settings → System; failing sensors are turned off until "Check again".
- Documentation: the current checklist is docs/CONSOLE-CHECKLIST.md; history (PLAN, M0–M4, ux3, notes) is in docs/archive/.
