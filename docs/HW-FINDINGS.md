# HW-FINDINGS: what can actually be shown (PS5 CFI-12xx, kernel 12.60, run 1)

Basis: the owner's probe report (H1–H17, X1–X6), a series of 34 samples over 66 s (`docs/hw/series-sample.csv`, relative time).
For cross-checking: ps-export-bridge demo data (13.60, another console, heavy game) and the drakmor/ps5-hwinfo sources.
Raw data is not included in the repo (it contains identifiers). Machine-readable catalog: `docs/hw/metrics.json`; implementation: `docs/HW-STATUS-SPEC.md`.
Labels: **fact** = visible in the data; **inference** = follows from the numbers but not confirmed by a separate experiment.

## What we show
| Group | Metric | Observed on console | Source | Polling | Verdict |
|---|---|---|---|---|---|
| Temperatures | CPU, °C | 43–46 (PEB in game: 87) | `sceKernelGetCpuTemperature` | 3 s | show |
| | SoC, maximum of 16, °C | 41–44 (PEB 84) | `sceKernelGetSocSensorTemperature(0..15)` | 6 s | show |
| | 16 SoC sensors, °C | 37–41 | same | 6 s | secondary, collapsed |
| Cooling | fan, % | 10.1 without a game; 18.6 in game | duty / 1024 | 3 s | show |
| Power | SoC, W (rails 0+1) | 6.9 without a game; 29.7 in game | `sceKernelGetSocPowerConsumption` | 3 s | show |
| | SoC peak since power-on, W | 51.5; later ≈101 (estimated from the series) | rails 2+3 | 3 s | secondary |
| Clocks | GPU, MHz | 900 / 1800 (PEB 2150) | `sceKernelGetSocClock[20]` | 3 s | show |
| | CPU, MHz (maximum of 8 cores) | 3200 | `sceKernelGetCpuCoreClock` | 3 s | show |
| | per 8 cores, MHz | 800 / 3200 | same | 3 s | secondary |
| CPU load | total, % | 23–31 | idle threads | 3 s | show |
| | 16 lanes, % | 1–54 | same | 3 s | secondary, mini bars |
| Memory | game memory, GB | ≈6.1 | RSS of the `eboot.bin` process | 12 s | show |
| | swap: used / total | 0 / 11.1 GB | `vm.swap_total`, `vm.swap_avail`×16 KB | 12 s | secondary |
| Storage | internal: free / total | 263.8 / 673.9 GB | `statvfs("/user")` | 60 s | show |
| | external and USB: free / total | one disk, 3.99 TB total | `statvfs("/mnt/ext*","/mnt/usb*")` | 60 s | show if mounted |
| Game/processes | game title id | detected | `sceKernelGetAppInfo` +0x10 | 12 s | show |
| | game CPU share, %; top-5 processes; process count | 22; –; 98 | `kern.proc` | 12 s | secondary (3 metrics) |
| System | model, firmware, uptime | CFI-1216A, 12.60 | `HwModelName`, `kernel_get_fw_version`, `kern.boottime` | once | show (3 metrics) |
| | power-ons; runtime, h | decoded | ICC | once per page open | secondary (2 metrics) |

"Overview" is not separate metrics but large cards built from the groups: CPU °C, SoC °C, fan, W, CPU load, GPU clock, game.

## Interpretation errors
1. **The 133 W power figure is wrong** (fixed). Rails 2/3 are not "CPU+SoC" and "CPU IO", but the maxima of rails 0/1. Facts: on
   the game → menu transition rail 0 dropped from 24 to 6 W, while rails 2/3 did not change by a single mW; word 26 = rail 2 + rail 3
   exactly; the voltages are the same pairwise; in `series.csv` the difference "sum − rail 0" is almost constant (106.6–107.9 W).
   On the PEB the pairs are 96.4/100.8 and 10.3/11.8 W: "peak ≥ current". The sum of all rails (PEB, our round 2) overstates power
   several times over. Correct: rail 0 + rail 1. This is SoC power, **not** wall consumption.
2. **Power words 25 and 27**: 25 = die temperature in m°C (43000/40500, matched the CPU sensor), 27 = peak
   temperature (46). Word 24 holds packed temperature bytes (46, 45).
3. **H15, runtime 0 and `count=4707284156416`** (fixed). The response starts with a zero u32: runtime =
   `{0, –, u64 seconds}`, cycles = `{0, power-ons, power-offs}`. PEB and ps5-exporter read the u64 from the start, so they
   lack these metrics too. `IccGetCountTime` repeats the same numbers: `{power-ons, n, 0, power-offs, n, 0, u64 runtime,
   u64 another time}`. Power-ons exceed power-offs by 1: the console is running. Inference: `n` and the second time are rest
   mode (the n are equal, about 11.6 h per cycle). Both times are multiples of 60 s, so counting is in minutes.
4. **Network counters are shifted by 24 bytes** relative to the SDK `if_data` (fixed, experimental). With the shift,
   on lo0 received = sent packets, and on wlan0 ≈233 B per sent packet. The `rx_bytes` field was not read in the run;
   probe now writes `raw_u64` for verification. Until it is verified we do not show the network.
5. **The mount point list was truncated at 128** (fixed): 115 of 128 were sandbox nullfs, the external disk did not
   make it into the list. Now the size is queried beforehand and system filesystems are hidden.
6. **Process CPU "1086 %" / "355 %"** — percentages of one lane. Share of total CPU = value / 16: game 22 %; `idle` and
   `SceIdleCpuRv` are idle, we drop them. Cross-check: 100 − (1086.5+93.1)/16 = 26 % versus 31 % in H12 (a different second).
7. **`ms` in the report is not the call cost.** Almost all the time goes to the `fsync` of the crash marker: ≈10 ms per call, even for
   one that returned an error immediately. The real call cost has not been measured; H6 without markers took 1 ms.
8. **The FPS marker was lost** (fixed): a nested `GetAppInfo` call erased it, and a crash in ioctl would not have reached skip.
9. Sizes: "3.8 TB" is MiB/10⁶; the correct value is 3.99 TB (3.63 TiB). The UI uses decimal GB, as in the PS5 menu.

## Step analysis
| Step | Result | Assessment |
|---|---|---|
| H1 | yes | `GetCpuFrequency` is always 3.2 GHz (nominal), TSC not needed; we use H11 |
| H2, H7 | no, 0 OIDs | the very first "next OID" request (`{0,2}`) was rejected, while access by name (`{0,3}`) works: enumeration is closed. The error code was not recorded. No workaround needed: the useful names are known; the steps can be removed |
| H3 | yes | `kern.cp_times` and loadavg are unavailable; processes are usable after normalization |
| H4, H14 | partial | direct 13.04 GB is a constant (same on PEB); "free" → ENOMEM; flexible 8.48/8.59 GB is apparently our process's quota, not the system's; `swap_reserved` is garbage |
| H5 | yes | `/data` = `/user` (one volume); empty `/mnt/usbN` return the 2 MB tmpfs `/mnt`: compare `st_dev` with `/mnt`; do not show system partitions |
| H6 | shift | see item 4; link/baudrate are unreliable |
| H8 | yes | the 16 values differ by 1–4 °C, sensor locations unknown; #0 is always lower than the rest (PEB 66 vs 73–84), so it is unsuitable as "SoC temperature" — we take the maximum |
| H9 | yes | a constant 18.6 % in the series; no rpm; the second argument (`chassis`) is not decoded |
| H10 | yes | P = V·I holds on all rails; rails 4–7 are zero |
| H11 | yes | of 26 domains only 20 and 25 change (25 repeats GPU); the rest matched the PEB console — a table of constants. 8 cores, not 16 |
| H12 | yes | all 16 lanes; lanes 0–8, 10, 12 are stable (σ ≤ 1.3 %), the others vary from 1 to 43 % |
| H13 | yes | the user-space version 13.090.001 is spoofed, the kernel version 12.60 is the correct one; `shape` 255 — no data |
| H15 | yes, after fix | USB/BD power = 1/1: useless to the user |
| H16 | yes | the title id is correct; the application and snapshot counters (0) are doubtful |
| H17, X6 | yes | identifiers: **never show and never call in ps5-dash** |
| X1 | yes | gave the "no game" sample: GPU 900 MHz, cores 4–7 at 800 MHz, SoC 6.9 W, fan 10.1 % |
| X2 | no | there are no `/dev/nvme*` nodes, the SSD appears as `ssd0` with its own driver: SMART is unavailable this way |
| X3 | no | the game was closed: there was no `eboot.bin` process, `/dev/dce` was never reached. The method is **unverified** |
| X4 | yes | page tables: debug data, meaningless to the user |
| X5 | partial | only `GetCountTime` is useful; kernel heap 468 MB, power-on reason, Floyd, BootTimestamp are debug data; `IsThermalAlert` returned 0, but "no alert" cannot be told from "no data"; `GetBioUsageAll`, `GetCpuUsageAll` → EINVAL |

## What we do not show
- Privacy: serial number, PSID, IDPS, SoC id, MAC, ident and disk names, hostname/uuid.
- Constants: 24 clock domains, `GetCpuFrequency`, direct memory size.
- Misleading: the sum of 8 rails, flexible memory, the software version from user space, `soc0` as "SoC".
- Useless: volts and amps, wired, page tables, heap, USB/BD power, mount points, `/dev`.

## Schedule
Only while the "PS5 Status" page is open (an SSE `hw` subscription or a fresh `GET /hw`); there is no background polling.

| Period | What | Calls |
|---|---|---|
| 3 s | CPU °C, fan, power, GPU and core clocks, CPU load (difference between ticks, no `sleep(1)`) | 6 |
| 6 s | 16 SoC sensors | 16 |
| 12 s | processes, game, swap | 4 |
| 60 s | disks | up to 11 `statvfs` |
| once | model, firmware, boot time; runtime and power-ons | 5 |

- Budget: on average no more than 1 % of one CPU lane (30 ms per 3 s). Verify by measuring on the console before release.
- No `fsync` on every call: with a permanently open page that is hundreds of thousands of SSD writes per day. The marker is written only on the first call of a function
  on a given "firmware + ps5-dash version" pair; after that, bookkeeping is in memory.
- Hang: calls run in one worker thread; no answer in 2 s → the group is `unavailable`, no second thread is started,
  the function stays in skip until a manual reset. Crash: marker → skip on the next start, the other groups keep working.

## Experimental and gaps
- **Network (receive/transmit speed)**: awaiting confirmation of the layout.
- **Rest-mode time**: awaiting confirmation of its meaning.
- **FPS**: on this same model (CFI-1216A, 12.20) the PEB authors saw a kernel crash when querying `/dev/dce` with a suspended
  game. Only in probe, on an explicit button, not in ps5-dash.
- **GPU load**: no source; indirectly — GPU clock and SoC power. **GPU temperature**: no separate sensor was
  identified. **SSD SMART/temperature, Wi-Fi RSSI, rpm, free RAM**: no source.
- Power: which blocks rail 0 feeds (GPU only or the whole die) is not established — we write "SoC", not "GPU".

## What to check next (probe, on the console)
1. H6 before and after downloading a file of known size: `raw_u64` and `rx_bytes` must grow by that size.
2. H15 with a 10-minute pause (runtime +600 s), then before and after rest mode (the second time and `rest_in`).
3. H10 in the menu right after power-on and after a heavy game: `peak_w` only grows, `total_w` ≤ `peak_w`.
4. Pure call cost: measure `clock_gettime` around a call without a marker.
5. X3 — only with a game in the foreground and ready for a reboot.
