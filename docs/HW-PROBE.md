# HW probe: hardware and load diagnostics (ps5-dash-probe.elf only)

The "Hardware and load" section on the `/probe` page. Everything is read-only: no writes to hardware/registers, no ioctl
that changes state. Each step is a separate thread with a timeout (`task_run_timeout`); before each risky
call (sce*, getfsstat, each sysctl OID, NVMe ioctl) the call name is written to `/data/ps5-dash/probe-hw/inflight.txt`
(+fsync). If the payload crashed, on the next start that call goes into `skip.txt` and is no longer executed
(the "Clear skip list" button resets the list). Results are saved after each step:
`/data/ps5-dash/probe-hw/{H1..X2}.json`, `hw.json`, `sysctl.txt`.

## Steps
| Step | What | Source |
|---|---|---|
| H1 | CPU/SoC (sensor 0) temperature, CPU frequency, TSC, model (CFI-…) | `sceKernelGetCpuTemperature(int*)`, `sceKernelGetSocSensorTemperature(int,int*)`, `sceKernelGetCpuFrequency(void)`, `sceKernelGetHwModelName(char*)` — SDK `samples/hwinfo/main.c`; `sceKernelGetTscFrequency(void)` — OpenOrbis |
| H2 | full sysctl dump (`{0,2}` next, `{0,1}` name, `{0,4}` type), value ≤4 KB, ≤30000 OIDs, ≤80 s → `/probe/hw/sysctl.txt` | FreeBSD kern_sysctl |
| H3 | per-core load (`kern.cp_times`, 2 samples 1 s apart), loadavg, uptime, top-20 processes (CPU% from the `ki_runtime` delta, `ki_pctcpu`, RSS, VSZ) | kinfo_proc |
| H4 | RAM (`hw.physmem`, `vm.stats.vm.*`, swap), direct/flexible memory | `sceKernelGetDirectMemorySize`, `sceKernelAvailableFlexibleMemorySize(size_t*)`, `sceKernelAvailableDirectMemorySize(off_t,off_t,size_t,off_t*,size_t*)` (OpenOrbis) |
| H5 | statvfs of known mount points (/data, /user, /system*, /mnt/usb*, /mnt/ext*…), `getfsstat` (via dsym), /dev (nvme/da/pass…), `kern.disks`, `kern.geom.confxml` (only name/descr/mediasize; `<ident>` = serial number dropped) | |
| H6 | interfaces: up/running, MTU, RX/TX bytes/packets/errors (SDK offset + 24 B, checked via `raw_u64`) | getifaddrs/if_data |
| H7 | all sysctl OIDs matching temp/therm/fan/volt/power/freq/clock/usb/bluetooth/battery/sensor/gpu/smu/icc/sce… (≤400) | |
| X1 ⚠ | SoC sensors 1..7, `sceKernelGetCurrentFanDuty(uint16_t*,uint64_t*)`, `sceKernelGetSocPowerConsumption(void*)`, `sceKernelGetSocClock(uint32_t*)`, `sceKernelGetCpuCoreClock(int*)`, `sceKernelGetCpuUsageAll(int*,int*)`, `sceKernelIccGetPowerOperatingTime`, `sceKernelIccGetPowerNumberOfBootShutdown` — raw u32 arrays | unofficial signatures: Marice/ps5-exporter, X1NONs/PrefBar, strongt1me/ps5-cooling-system-center-pro, aloksaurabh/elf-arsenal |
| X2 ⚠ | NVMe SMART: `open(/dev/nvmeN, O_RDONLY)` + `NVME_PASSTHROUGH_CMD` GET LOG PAGE 0x02 (temperature, wear %, hours, written, unsafe shutdowns, media errors) | SDK `dev/nvme/nvme.h` |
| H8 | temperatures: CPU + SoC sensors 0..15 (each index has its own marker) | `sceKernelGetCpuTemperature`, `sceKernelGetSocSensorTemperature(int,int*)` |
| H9 | fan: duty 0..1024 → % | `sceKernelGetCurrentFanDuty(uint16_t*,uint64_t*)` |
| H10 | power: rails {mW,mV,mA} → W/V/A; `total_w` = rails 0+1, `peak_w` = rails 2+3 (maxima, see HW-FINDINGS.md), P=V·I check, raw 28 words | `sceKernelGetSocPowerConsumption(void*)` (1 arg, the kernel writes 0x70 B) |
| H11 | frequencies: all nonzero SoC domains (20 = GPU, 23 memory, 24 fabric), MHz per core | `sceKernelGetSocClock(uint32_t*)`, `sceKernelGetCpuCoreClock(int*)` |
| H12 | CPU load: 16 lanes, 2 samples 1 s apart from idle threads (`SceIdleCpuN`, 13 = `SceIdleCpuRv`) | `sceKernelGetCpuUsage(buf[3072×40],int*)`, `sceKernelGetThreadName` |
| H13 | software (user-space) and kernel (BCD) versions, chassis shape, model, boot time, uptime | `sceKernelGetSystemSwVersion`, `kernel_get_fw_version`, `sceKernelGetBasicProductShape`, `kern.boottime` |
| H14 | memory: direct/flexible (+configured), swap, wired vm0/vm10 | `sceKernelConfiguredFlexibleMemorySize`, `vm.swap_*`, `vm.stats.vm{0,10}.v_wire_count` |
| H15 | ICC: USB/BD power, runtime (s), power-ons/offs, `GetCountTime` | `sceKernelIccGet{USB,BD}PowerState(uint8_t*)`, `…PowerOperatingTime`, `…PowerNumberOfBootShutdown(u32[])`, `…GetCountTime(u32[])`; the first word of the response is 0 |
| H16 | processes by name (CPU-s, RSS, instances, top 30), foreground game (title id), count of applications and screenshots/videos (no names) | kinfo_proc, `sceKernelGetAppInfo(pid,buf)` +0x10 |
| X3 ⚠ | FPS: 2 reads of the flip counter 1 s apart, only if the game is in the foreground | `ioctl(/dev/dce, 0x80308217, {0x10000000A, 0x8000000000, out})` +8 |
| X4 ⚠ | CPU/GPU page tables | `get_page_table_stats(0, 1/2, &total, &free)` |
| X5 ⚠ | extra getters with unknown layout (raw words): thermal alert, power-up cause, CP/Cpumode/UniversalMode, ICC version (Floyd), ICC time, heap, I/O (`GetBioUsageAll`), `GetCpuUsageAll`, `GetCpuUsageProc` | see docs/HW-SOURCES.md |

Round 2 repeats everything that ps-export-bridge and ps5-exporter read, using their methods (table and differences: `docs/HW-SOURCES.md`).
Round 2 output buffers sit at the end of an mmap region before a PROT_NONE guard page: if a call writes more than expected,
it crashes (marker → skip) instead of corrupting memory.

## Live values and time series
The "Live values" card: polls `GET /probe/hw/api/live?since=N` every 2 s (XHR, no SSE: simpler for old WebKit),
sparklines (canvas 2D, the last 300 samples ≈ 10 min): CPU °C, SoC0 °C, fan %, CPU load %, power W,
GPU MHz, FPS. The sampler runs only when enabled ("Enable (10 min)", `POST /probe/hw/api/live?on=1&min=10`) or while a
recording is running (`?record=N`, 1..240 min → rows in `/data/ps5-dash/probe-hw/series.csv`). FPS in live — only with the flag (exp.).
Every call in live gets a `live:<function>` marker; the whole sample has a 4 s timeout; a hang → live is turned off, the call goes into skip.
A call that crashed in a step (for example `sceKernelGetCurrentFanDuty`) is not called in live either.
Export: `/probe/hw/series.csv` (in-memory window, up to 600 samples = 20 min), `/probe/hw/series.csv?file=1` (recording),
JSON report — the `hw` section (`schema:2`, `live`).

All sce* are resolved at runtime (`ps5_dsym` over libkernel_sys/libkernel/libkernel_web) — no new imports
(`make check-imports`). A missing symbol → `"missing":true`, no call.

## Not implemented / limitations
- ATA SMART for USB disks (SAT via CAM) — none; X2 only reports the presence of `/dev/xpt0`, `/dev/pass*`.
- GPU: no load figure (we do not touch GNM/AGC); GPU frequency — only the raw `sceKernelGetSocClock` domains (X1, per
  community data gfx ≈ word 20).
- Wi-Fi RSSI, DualSense battery, list of BT/USB devices: there is no separate safe API; whatever is in sysctl is in H7/H2.
- `sceKernelGetHwSerialNumber`, OpenPsId, MAC, IP are not called/collected; in sysctl, values with serial/uuid/
  psid/mac/ether/hostname/ident… → `<masked>`, MAC/IPv4 in text → `x`.

## Owner's procedure (PS5 12.60), round 2
Safe → experimental. After each crash: restart the ELF, open `/probe` (at the top "Last run crashed
on call …" — it is already in skip), continue from the same place.
1. Run `ps5-dash-probe.elf`, open `http://<PS5>:<port>/probe`, the "Hardware and load" block.
2. "Collect all hardware" (H1–H16, ~2.5 min). Check in the summary: temperatures, fan %, power, GPU MHz, CPU lanes.
3. "Live values" → "Enable (10 min)": the values update every 2 s, the sparklines grow (check with the D-pad and from a phone).
4. Start a game, return to the page (from a phone/PC): H16 → `foreground_title`; then X3 (double press) → FPS.
   If X3 passed — enable the "FPS" flag in the live values.
5. "Record 15 min" (the FPS flag optional), play, then "CSV (recording)".
6. X4, then X5 (in the menu and once more in a game — to decode the raw words), X1/X2 from round 1 if desired.
7. Send: `probe-report.json` ("Download report"), `probe-hw-series.csv` (recording), `inflight.txt`/`skip.txt` (if present),
   the log `/data/ps5-dash/*.log`; what the indicator/fan (by ear) did during the recording.

## Owner's procedure (round 1, for reference)
1. Run `ps5-dash-probe.elf`, open `http://<PS5>:<port>/probe`, the "Hardware and load" block.
2. "Collect all hardware" (H1–H16). If the payload crashed — restart the ELF, open
   the page: the top of the block will show "Last run crashed on call …"; "Collect all hardware" again.
3. Download `sysctl.txt` and `probe-hw.json` (or the general "Download report" — it has the `hw` section).
4. Only then X1 (double press), then X2. On a crash — restart and repeat (the crashed call is skipped).
5. Send: `probe-report.json`, `sysctl.txt`, `/data/ps5-dash/probe-hw/inflight.txt` and `skip.txt` (if present),
   the log `/data/ps5-dash/*.log`; a photo of the summary if desired.
