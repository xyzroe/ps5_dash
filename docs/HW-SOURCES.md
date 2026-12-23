# HW sources: what ps-export-bridge / ps5-exporter read and how, and what we have of it (probe, round 2)

> After the run on 12.60 some of the interpretations below were refined: the rail sum, the ICC layout, `if_data` — see `docs/HW-FINDINGS.md`.

Studied (clones outside the repo, 2026-12-21):
- **PEB** = [corgan2222/ps-export-bridge](https://github.com/corgan2222/ps-export-bridge), `src/collect/*.c`, `src/main.c`.
- **PE** = [Marice/ps5-exporter](https://github.com/Marice/ps5-exporter) — the predecessor of PEB (same author, PEB README:418),
  `src/{metrics,sensors,cpuload,fps,optional,probe}.c`. The collectors are almost identical to PEB (call diff below).
Both projects are GPL (GPL-3.0-or-later per the README), like ours; the owner allowed reuse with attribution →
`THIRD_PARTY_NOTICES.md`. We wrote the code ourselves, from their descriptions (signatures, buffer sizes, units, ranges).

## How they resolve symbols and protect themselves
| | PEB / PE | Ours |
|---|---|---|
| Symbols | SDK stubs for the "known" ones (CpuTemperature, SocSensorTemperature, CpuFrequency, HwModelName, SystemSwVersion, DirectMemory) — direct imports; the rest via `optional.c`: `kernel_dynlib_dlsym(pid, 0x1 libkernel, name)`, then `kernel_dynlib_resolve(nid_encode(name))`, cached | everything via `ps5_dsym` (libkernel_sys/libkernel/libkernel_web) at runtime; no new imports (`make check-imports`) |
| Crash protection | range checks on values; for GetCpuUsage and /dev/dce — an mmap buffer with a guard page; FPS — only if the game is in the foreground, backoff 5→20 s | same + every output buffer at the end of an RW region before a PROT_NONE guard page, an `inflight.txt` marker (fsync) before EVERY call, a skip list after a crash, each step in a thread with a timeout, live — 4 s timeout per sample, hang → stop + skip |
| Frequency | metrics — on every Prometheus scrape; CPU-load thread every 2 s; FPS thread every 1 s | steps — on a button; live — every 2 s only while the page is open/enabled (10 min) or a recording is running |

## Metric → theirs → ours
PEB rows = `src/collect/<file>:<line>`, PE — the same code in `src/<file>` (unless noted).

| Metric | How they read it (PEB) | Type / units / check | Ours |
|---|---|---|---|
| CPU temperature | `sceKernelGetCpuTemperature(int*)` metrics.c:79 | °C, -100..200 | H1, **H8**, live |
| SoC temperatures | `sceKernelGetSocSensorTemperature(int idx, int*)` idx 0..15, metrics.c:87 | °C, -100..200 | **H8** (0..15, each index has its own marker), live; earlier X1 1..7 |
| CPU frequency | `sceKernelGetCpuFrequency(void)->long` metrics.c:100 | Hz | H1 |
| CPU core frequencies | `sceKernelGetCpuCoreClock(int* mhz[16+])` sensors.c:134 | MHz/core, 1..10000 | **H11**, live (core 0) |
| GPU frequency and SoC domains | `sceKernelGetSocClock(uint32_t* [64])` sensors.c:118; domain 20 = GPU (900 menu / ~2150 game), 23 memory, 24 fabric (names from drakmor/ps5-hwinfo) | MHz, 26 domains | **H11** (all nonzero domains), live (GPU) |
| Fan | `sceKernelGetCurrentFanDuty(uint16_t* duty, uint64_t* chassis)` sensors.c:45 (drakmor/fan_target) | duty 0..1024 → ratio | **H9**, live (%) |
| Power | `sceKernelGetSocPowerConsumption(void*)` ONE argument, the kernel always writes 0x70 bytes (a smaller buffer hung the console in ps5upload); 8 rails {mW, mV, mA} + aux sensors.c:70 | W/V/A; a rail is valid at ≤400 W, ≤3 V, ≤400 A and ≠0; total = Σ mW | **H10** (rails + P=V·I check + raw 28 words), live (sum, rail 0 = GPU) |
| CPU load | `sceKernelGetCpuUsage(entries, int* count)` records {pid,tid,user tv,sys tv} 40 B, room for 3072; idle threads by name `sceKernelGetThreadName(tid, char[64])`: `SceIdleCpuN`, lane 13 = `SceIdleCpuRv`; load = 1 − Δidle/Δwall cpuload.c:107 | fraction 0..1 for 16 lanes | **H12** (2 samples 1 s apart), live (average + per lane); H3 — `kern.cp_times` (cross-check) |
| Game FPS | `ioctl(open("/dev/dce",O_RDWR), 0x80308217 (fallback sign-ext.), {selector 0x10000000A, mask 0x8000000000, out})`, flip counter u64 at offset 8; only with the game in the foreground (eboot.bin + AppInfo) fps.c:66–160 | frames/s, ≤240 | **X3** (exp.), live behind the "FPS" flag |
| Running game | kinfo_proc `eboot.bin` → `sceKernelGetAppInfo(pid, out[128])`, title id at +0x10 metrics.c:380 | 9-char string | **H16** `foreground_title` (the title id is not a console identifier) |
| Model | `sceKernelGetHwModelName(char*)` | CFI-… | H1, H13 |
| Software version | `sceKernelGetSystemSwVersion(blk 0x28: u32 size, string at +8)` + `kernel_get_fw_version()` BCD 0x13600007 → 13.60 (chains spoof the first) metrics.c:417 | string | **H13** (both) |
| Chassis shape | `sceKernelGetBasicProductShape(int*)` (declared, PE probe.c:110) | int | **H13** |
| Uptime | sysctl `{CTL_KERN, KERN_BOOTTIME}` metrics.c:114 | s | H3, **H13** |
| Direct memory | `sceKernelGetDirectMemorySize()`, `sceKernelAvailableDirectMemorySize(0,total,0,&start,&largest)` metrics.c:129 | bytes | H4, H14 |
| Flexible memory | — (PE probe: `sceKernelAvailableFlexibleMemorySize`, `sceKernelConfiguredFlexibleMemorySize(size_t*)`) | bytes | H4 + **H14** (configured) |
| Swap, wired | `vm.swap_total`, `vm.swap_avail`×16 KB, `vm.stats.vm0/vm10.v_wire_count`×16 KB (vm.stats.vm.* fails on 13.60) metrics.c:161 | bytes | **H14**; H4 (`vm.stats.vm.*`) |
| Page tables | `get_page_table_stats(vm 0, type 1 cpu / 2 gpu, &total, &free)` metrics.c:171 | count | **X4** (exp.) |
| FS / storage | `getmntinfo(MNT_NOWAIT)`, without devfs/nullfs/tmpfs/procfs; size/avail/free metrics.c:197 | bytes | H5 (`getfsstat` via dsym + statvfs) |
| Games (library) | `/user/app`, `/system_data/priv/appmeta` (names, art) main.c | — | **H16**: entry count only |
| Screenshots/video | `/user/av_contents/*` (captures.c) | — | **H16**: file count and bytes, no names |
| USB/BD power | `sceKernelIccGetUSBPowerState(uint8_t*)`, `…BDPowerState(uint8_t*)` sensors.c:156 | 0/1 | **H15** |
| Runtime, cycles | `sceKernelIccGetPowerOperatingTime(uint64_t*)` s, `…PowerNumberOfBootShutdown(uint64_t*)` sensors.c:173 | s / count | X1 (raw) → **H15** (decoded) |
| Processes | sysctl `{KERN_PROC, KERN_PROC_PROC}`, step = `ki_structsize`, aggregated by name: Σ`ki_runtime`, Σ`ki_rssize`×16 KB metrics.c:333 | s / bytes | H3 (top by Δ), **H16** (by name, top 30) |
| Network: counters | getifaddrs/if_data — DISABLED in PEB (the if_data layout does not match, counters are "small") metrics.c:241 | — | H6 (we read them, verify on the console!) |
| Network: IP/MAC/MTU | getifaddrs + SIOCGIFMTU metrics.c:259 | — | we do NOT repeat IP/MAC (privacy); MTU is in H6 |
| Trophies, PSN, playtime (sl2_log.db), notifications, start/shutdown | trophies.c, psn*.c, playtime.c, power.c | — | NOT doing: account data / not hardware reads |
| ShadowMountPlus, GTA6 stats | HTTP 127.0.0.1:10101, mdbg reads game memory | — | out of scope |

### PEB ↔ PE differences (cross-check)
- PE `probe.c` (dev-only) declares `sceKernelGetSocPowerConsumption(uint64_t* out, double reserved)` — with an extra double
  (our round-1 X1 called it the same way); PEB — one argument. The argument in xmm0 does not affect the call; H10 calls with one.
- FPS: PE polls /dev/dce without the "game in foreground" check; PEB added it after a kernel crash on 12.20 (CFI-1216A)
  with a suspended game. Ours is the PEB variant.
- PE probe additionally: `sceKernelGetCpumode(void)->int`, `sceKernelGetUniversalMode(int*)`, `sceKernelGetCpuUsageProc(pid, buf, int*)`,
  `sceKernelIccGetThermalAlert` (not exported on 13.60 — their payload failed to start because of the direct import; ours uses dlsym → `missing`).
  All of this is in **X5**.
- `sceKernelGetCpuUsageAll` (PE v0.2.0) on 13.60 → 0x80020016; we keep it in X1/X5 for comparison on 12.60.
- Cross-checks in the report: power P=V·I per rail (`p_eq_vi`); load H12 (idle threads) vs H3 (`kern.cp_times`);
  CPU frequency H1 vs H11; uptime H3 vs H13; user-space software version vs kernel.

## Beyond their set (ours)
- **X2** NVMe SMART (SSD temperature, wear %, hours, written, unsafe shutdowns, media errors) — round 1.
- **X5** read-only getters from the SDK v0.50 stubs (signatures unknown → two guarded pointers, raw words, strings of ≥5
  characters are masked): `sceKernelIccGetThermalAlert`, `…IccIsThermalAlert` (throttling/overheat flags),
  `…IccGetPowerUpCause`, `…IccGetCPMode`, `…IccGetCountTime`, `…IccGetBootTimestamp`, `…IccGetFloydVersion` (ICC/EMC version),
  `…IccGetBDDriveChuckingState`, `sceKernelGetCpumode`, `…GetCpumodeGame`, `…GetUniversalMode`, `…KernelHeapUsage`,
  `…GetBioUsageAll` (storage I/O), `…GetCpuUsageAll`, `…GetCpuUsageProc`.
- H2/H7: the whole sysctl (sensors/USB/BT if present).
- Live + CSV time series + recording for N minutes (theirs is Prometheus/HA only).
- Deliberately not called: `sceKernelIccGetHwInfo`, `sceKernelGetMainSocId`, `sceKernelGetHwSerialNumber`, OpenPsId (may
  contain board/chip/console identifiers); `Icc*Log` (large logs); any Set/Control/Notify/Indicator/Buzzer.

## What is missing and why
- GPU load (%) — nobody has a safe source (we do not touch GNM/AGC counters); indirectly: rail 0 (W) + GPU frequency.
- Voltages/currents per rail — available (H10), but rail names other than 0 are community guesses.
- Wi-Fi RSSI, DualSense battery, list of USB/BT devices — no public read-only API found (H7 will show what is in sysctl).
- ATA/SMART of USB disks (SAT via CAM) — none (risk of an ioctl to a foreign device; X2 reports `/dev/pass*`, `/dev/xpt0`).
