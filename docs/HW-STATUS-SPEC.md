# HW-STATUS-SPEC: "PS5 Status" page (ps5-dash)

What we show and why — `docs/HW-FINDINGS.md`. Formulas, ranges, intervals — `docs/hw/metrics.json`.
Response schema — `docs/schemas/hw.schema.json`, example — `docs/hw/hw-response.sample.json`.

## 1. API
`GET /api/v1/hw` → 200, the latest in-memory snapshot; the handler does not read sensors itself. A request extends polling by 10 s.
The first request after a pause returns the static fields and `status: "pending"` for the other groups.

Each group has `status`, `age_ms` and fields. Groups: `temps`, `cooling`, `power`, `clocks`, `cpu`, `memory`, `storage`, `game`, `system`.

| `status` | When | Fields |
|---|---|---|
| `ok` | fresh data | present |
| `pending` | not measured yet; for the CPU, a second sample is needed | none |
| `stale` | age exceeds three group intervals | last values |
| `unavailable` | no such function, error, value out of range, call in skip | none; `reason`: `missing` / `error` / `range` / `skipped` / `hung` |

- Units: °C, W, MHz, %, bytes, seconds; numbers, not strings. An unavailable field inside a working group is `null`.
- `temps.soc_c` has exactly 16 elements, `cpu.lanes_pct` 16, `clocks.cores_mhz` 8; gaps are `null`.
- `game.title_id` = `null` with `status: "ok"` means "no game running".
- Errors: 404 `hw_disabled` if the section is turned off by the `hw_enabled` setting (default `true`).
- `POST /api/v1/hw/reset` — clear the skip and the list of verified calls (normal CSRF check). Response `{ok:true}`.

## 2. SSE
- `GET /api/v1/events?hw=1` — the normal stream plus `hw` events. Without the parameter, `hw` events are not delivered.
- `hw` — an object of the same shape, but only with the changed groups; the client replaces a group as a whole. At most once every 3 s.
- `sse.c` needs a topic mask on the client and on the event, and a counter `sse_clients_topic(SSE_HW)`. The event ring is shared, so
  `hw` events must not push out the others: keep only the latest one.
- Leaving the page or `visibilitychange: hidden` → the client reopens the stream without `hw=1`. The limit of 6 streams is unchanged.
- Without SSE: `GET /hw` every 3 s while the page is visible.

## 3. Polling
Run condition: `sse_clients_topic(SSE_HW) > 0` or the last `GET /hw` was less than 10 s ago. Otherwise the thread sleeps on a condvar.

| Tick | Period | Groups |
|---|---|---|
| fast | 3 s | temps.cpu_c, cooling, power, clocks, cpu |
| medium | 6 s | temps.soc_c, temps.soc_max_c |
| slow | 12 s | memory, game |
| disks | 60 s | storage |
| one-shot | when polling starts | system |

- One worker thread, calls run sequentially. Periods are multiples of 3 s; the medium and slow ticks do not coincide (3 s offset).
- CPU load: the difference between adjacent fast ticks. A window shorter than 0.5 s or longer than 10 s → reset the baseline, `pending`.
  Idle thread names are looked up once, tids are cached. Buffer 3072×40 B, as in probe.
- Output buffers sit at the end of a page before PROT_NONE (the `TAIL` code from `hw_sce2.c`); power needs at least 0x70 B.
- Budget ≤ 1 % of one CPU lane on average and ≤ 30 ms per fast tick. If a tick takes longer than 100 ms three times in a row — double the periods.
- The first read happens immediately, so the first numbers appear within 1 s, CPU load after 3 s.

### Protection
1. All `sce*` go through `ps5_dsym`; no symbol → `missing`, no new imports.
2. The `hw-inflight.txt` marker with `fsync` — only on the first call of a function for a "firmware + ps5-dash version" pair. After
   success the function is recorded in `hw-ok.json`. A marker found at startup → the function goes into skip.
3. A call longer than 2 s → `hung`: the function goes into skip, the groups become `unavailable`, we do not kill the thread and do not create a second one until restart.
4. Two errors in a row → the function is polled once every 60 s; a success restores the normal period.
5. Rest mode: a time jump of more than 10 s → reset the CPU and process baselines.
6. `/dev/dce`, NVMe, X4/X5 getters (except two ICC counters) and all identifier functions are not called in ps5-dash.

### Implementation
- Code: `src/core/hwstat.c` (polling, groups, JSON), `src/core/hwdec.c` (decoding, shared with probe), `src/ps5/hwstat_ps5.c`
  (calls, shared with probe), `src/core/hwstat_host.c` (mock for the host), `web/src/status.ts` (page).
- Two threads, both created when the page is first opened: `poll` makes all the calls, `watch` keeps the schedule, notices
  a hung call and sends SSE. A second polling thread is never created.
- Groups are read immediately at tick 0, then: SoC sensors — even ticks, processes and swap — 1, 5, 9…, disks — 3, 23, 43…
- For `statvfs` the limit is 10 s, not 2: an external disk needs time to spin up.
- A call that returned after being declared `hung` stays in skip, the rest of polling continues. If it never returns, until
  ps5-dash restarts all groups except `system` are `unavailable/hung`; after the restart only that call is disabled.
- One error in a row — the previous value is kept, the second — `unavailable`.
- A crash by signal inside an already verified call also leaves the marker (`hwstat_crash_note`); a kernel crash does not.
- `uptime_s` is recalculated at response time, there is no need to add `age_ms`.
- SSE: the full document comes first, then only the changed groups; an event is sent on every tick, even an empty one
  (`groups: {}`), which tells the page the data is fresh. A lagging client gets the full document again.
- Doubling the periods happens once (6/12/24/120 s) so the CPU window stays shorter than 10 s.

### Cost
| What | Value | Source |
|---|---|---|
| page closed | 0 calls, threads sleep | test `tests/hwstat-api.sh` |
| own work per tick (1500 threads, 100 processes) | 0.05–0.09 ms CPU, ≈0.002–0.003 % of one lane | `test_hwstat`, x64 host, sensors mocked |
| calls per minute | 20 ticks × 6 + 10 × 16 SoC + 5 × 3–4 + disks 11 ≈ 310 | schedule |
| `GET /hw` | ≈1.1 KB | `test_hwstat` |
| disk writes | only on the first calls of a version: a marker per function + `hw-ok.json` | |
| cost of the calls themselves on the console | **not measured** | the `hw: polling stopped after…` log line: average and maximum per tick |

## 4. Page
Entry: the "PS5 Status" item in the header menu. Gamepad navigation as on the other pages. No graphs or history.

1. **Overview** — large cards: CPU °C, SoC °C (maximum), fan % (bar), SoC power W, CPU load % (bar),
   GPU MHz, game (title id or "No game running").
2. **Processor**: 16 mini load bars, 8 core frequencies.
3. **Temperatures and power**: 16 SoC sensors, collapsed; caption "sensor locations unknown"; power peak.
4. **Memory**: game memory; swap — a bar, at zero — "not in use".
5. **Storage**: a row per disk, a "used" bar, "N free of M". Names: "Internal", "Extension N", "USB N".
6. **Processes**, collapsed: the game's CPU share, top 5, total processes.
7. **System**: model, firmware, uptime, power-ons, runtime.

| Value | Normal | Yellow | Red |
|---|---|---|---|
| CPU, SoC °C | < 85 | 85–94 | ≥ 95 |
| Fan % | < 60 | 60–84 | ≥ 85 |
| Disk, used % | < 85 | 85–94 | ≥ 95 |

Power, frequencies and CPU load are not colored: high load in a game is normal. The temperature thresholds are our choice,
not Sony data: the owner sees 37–46 °C, on the PEB the CPU hits 87 °C in a heavy game, so 87 is yellow, not red. The color is duplicated
by text ("hot"). A card returns to its previous color 2 °C below the threshold so it does not flicker.

States: `pending` — "…"; `stale` — the value is dimmed, "N s ago"; `unavailable` — a dash in "Overview", in the other
sections the row is hidden; if the whole group is unavailable — "Unavailable on this firmware". On `hung`/`skipped` the bottom of the page shows
the line "Some sensors were disabled after a failure" and a "Check again" button (`POST hw/reset`).

## 5. Formatting
| Quantity | ru | en |
|---|---|---|
| temperature | `45 °C` | `45 °C` |
| power | `29,7 Vt` | `29.7 W` |
| frequency | `1800 MGts`, from 1000 for the CPU: `3,2 GGts` | `1800 MHz`, `3.2 GHz` |
| percent | `23 %` | `23%` |
| size (decimal) | `263,8 GB`, `3,99 TB` | `263.8 GB`, `3.99 TB` |
| uptime | `2 d 3 ch`, `5 ch 12 min`, `5 min` | `2d 3h`, `5h 12m`, `5m` |
| runtime | `1 000 ch` | `1,000 h` |

Locale keys: `hw.*` in `web/locales/{ru,en}.json`. Numbers from the server are not localized. The client keeps counting uptime itself.

## 6. Privacy
- The response, logs, `diag` and SSE contain no serial numbers, PSID, IDPS, SoC id, MAC, IP, ident, disk names, hostname.
- Disks are named by mount point number. Process names appear only in `game.top`; they are not written to the log or `diag`.
- The LAN API has no authorization, like the rest of ps5-dash: the title id and process list are visible to everyone on the network.

## 7. Risks
| Risk | Mitigation |
|---|---|
| a call crashes the payload together with the dashboard | marker, skip, `hw_enabled`; only functions that passed probe on 12.60 |
| another firmware or model (Pro, Slim) | range checks, `unavailable` instead of numbers; check rails 2/3: word 26 = their sum, otherwise do not show the peak |
| polling interferes with the game | runs only while the page is open, budget, period doubling |
| cost of the calls not measured | measure in probe before shipping in a release |

## 8. Acceptance
1. Host tests with mock sensors: response schema, `pending → ok → stale`, error, hang, skip, CPU window.
2. Test: with no subscribers, no sensor calls are made in 15 s.
3. `check-imports` with no new imports; the `GET /hw` response ≤ 4 KB.
4. On the console: 30 min with the page open in a game without crashes; comparison with probe; closing the page stops polling.
