# Third-party notices

Code adapted (not copied verbatim) from GPL-3.0 projects; origin noted in the file headers:

| File | Based on | License |
|---|---|---|
| `scripts/check-imports.sh`, `scripts/allowed-imports.txt` | Transmission-PS5 `scripts/` | GPL-3.0 |
| `src/ps5/platform_ps5.c` (process list) | Transmission-PS5 `src/manager/procinfo.c` | GPL-3.0 |
| `src/ps5/platform_ps5.c` (home-screen tile) | leonida-enhanced-edition `src/webui_shortcut.h` | see that project |
| `src/ps5/platform_ps5.c` (notification) | ps5-payload-manager `src/notification.c` | GPL-3.0 |
| `build/Dockerfile`, `build/build.sh` | leonida-enhanced-edition `build/` | see that project |
| `src/probe/hw_sce2.c`, `src/probe/hw_live.c`, `src/probe/hw_core.c`, `src/ps5/hwstat_ps5.c` and `src/core/hwdec.c` (probe HW round 2 and the "PS5 status" page: call signatures, buffer sizes, rail layout/names, SoC clock domain indices, idle-thread CPU-load method, /dev/dce flip-counter ioctl, foreground-game check, plausibility ranges, units) | [corgan2222/ps-export-bridge](https://github.com/corgan2222/ps-export-bridge) `src/collect/{metrics,sensors,cpuload,fps}.c` and [Marice/ps5-exporter](https://github.com/Marice/ps5-exporter) `src/{metrics,sensors,cpuload,fps,probe}.c`, which credit drakmor/ps5-hwinfo, drakmor/fan_target, erickdavestech/ps5-hud-dualsense-overlay, porhe911 Common FPS for PS5, aloksaurabh/elf-arsenal | GPL-3.0-or-later (methods reimplemented; details docs/HW-SOURCES.md) |

Built with the PS5 Payload SDK (ps5-payload-dev/sdk, GPL-3.0-or-later with its own exceptions, not shipped in this repo).
