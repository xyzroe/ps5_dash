# HW probe: диагностика железа и нагрузки (только ps5-dash-probe.elf)

Раздел «Железо и нагрузка» на странице `/probe`. Всё только читает: без записи в железо/регистры, без ioctl,
меняющих состояние. Каждый шаг — отдельный поток с таймаутом (`task_run_timeout`); перед каждым рискованным
вызовом (sce*, getfsstat, каждый OID sysctl, NVMe ioctl) имя вызова пишется в `/data/ps5-dash/probe-hw/inflight.txt`
(+fsync). Если payload упал, при следующем запуске этот вызов попадает в `skip.txt` и больше не выполняется
(кнопка «Очистить список пропусков» сбрасывает список). Результаты сохраняются после каждого шага:
`/data/ps5-dash/probe-hw/{H1..X2}.json`, `hw.json`, `sysctl.txt`.

## Шаги
| Шаг | Что | Источник |
|---|---|---|
| H1 | CPU/SoC(сенсор 0) температура, частота CPU, TSC, модель (CFI-…) | `sceKernelGetCpuTemperature(int*)`, `sceKernelGetSocSensorTemperature(int,int*)`, `sceKernelGetCpuFrequency(void)`, `sceKernelGetHwModelName(char*)` — SDK `samples/hwinfo/main.c`; `sceKernelGetTscFrequency(void)` — OpenOrbis |
| H2 | полный дамп sysctl (`{0,2}` next, `{0,1}` name, `{0,4}` тип), значение ≤4 КБ, ≤30000 OID, ≤80 с → `/probe/hw/sysctl.txt` | FreeBSD kern_sysctl |
| H3 | загрузка по ядрам (`kern.cp_times`, 2 замера через 1 с), loadavg, аптайм, топ-20 процессов (CPU% по дельте `ki_runtime`, `ki_pctcpu`, RSS, VSZ) | kinfo_proc |
| H4 | ОЗУ (`hw.physmem`, `vm.stats.vm.*`, swap), direct/flexible память | `sceKernelGetDirectMemorySize`, `sceKernelAvailableFlexibleMemorySize(size_t*)`, `sceKernelAvailableDirectMemorySize(off_t,off_t,size_t,off_t*,size_t*)` (OpenOrbis) |
| H5 | statvfs известных точек (/data, /user, /system*, /mnt/usb*, /mnt/ext*…), `getfsstat` (через dsym), /dev (nvme/da/pass…), `kern.disks`, `kern.geom.confxml` (только name/descr/mediasize; `<ident>` = серийник отброшен) | |
| H6 | интерфейсы: up/running, MTU, baudrate, RX/TX байты/пакеты/ошибки/дропы | getifaddrs/if_data |
| H7 | все OID sysctl с temp/therm/fan/volt/power/freq/clock/usb/bluetooth/battery/sensor/gpu/smu/icc/sce… (≤400) | |
| X1 ⚠ | SoC-сенсоры 1..7, `sceKernelGetCurrentFanDuty(uint16_t*,uint64_t*)`, `sceKernelGetSocPowerConsumption(void*)`, `sceKernelGetSocClock(uint32_t*)`, `sceKernelGetCpuCoreClock(int*)`, `sceKernelGetCpuUsageAll(int*,int*)`, `sceKernelIccGetPowerOperatingTime`, `sceKernelIccGetPowerNumberOfBootShutdown` — сырые u32-массивы | неофициальные сигнатуры: Marice/ps5-exporter, X1NONs/PrefBar, strongt1me/ps5-cooling-system-center-pro, aloksaurabh/elf-arsenal |
| X2 ⚠ | NVMe SMART: `open(/dev/nvmeN, O_RDONLY)` + `NVME_PASSTHROUGH_CMD` GET LOG PAGE 0x02 (температура, % износа, часы, записано, unsafe shutdowns, media errors) | SDK `dev/nvme/nvme.h` |

Все sce* резолвятся во время работы (`ps5_dsym` по libkernel_sys/libkernel/libkernel_web) — новых импортов нет
(`make check-imports`). Отсутствующий символ → `"missing":true`, не вызов.

## Не реализовано / ограничения
- ATA SMART для USB-дисков (SAT через CAM) — нет; X2 только сообщает наличие `/dev/xpt0`, `/dev/pass*`.
- GPU: нагрузки нет (GNM/AGC не трогаем); частоты GPU — только сырые домены `sceKernelGetSocClock` (X1, по
  данным сообщества gfx ≈ слово 20).
- Wi-Fi RSSI, батарея DualSense, список BT/USB-устройств: отдельного безопасного API нет; что есть в sysctl — в H7/H2.
- `sceKernelGetHwSerialNumber`, OpenPsId, MAC, IP не вызываются/не собираются; в sysctl значения с serial/uuid/
  psid/mac/ether/hostname/ident… → `<masked>`, MAC/IPv4 в тексте → `x`.

## Порядок для владельца (PS5 12.60)
1. Запустить `ps5-dash-probe.elf`, открыть `http://<PS5>:<порт>/probe`, блок «Железо и нагрузка».
2. «Собрать всё железо» (H1–H7, около 2 минут; H2 самый долгий). Если payload упал — перезапустить ELF, открыть
   страницу: вверху блока будет «Прошлый запуск упал на вызове …»; снова «Собрать всё железо».
3. Скачать `sysctl.txt` и `probe-hw.json` (или общий «Скачать отчёт» — там раздел `hw`).
4. Только потом X1 (двойное нажатие), затем X2. При падении — перезапуск и повтор (упавший вызов пропустится).
5. Прислать: `probe-report.json`, `sysctl.txt`, `/data/ps5-dash/probe-hw/inflight.txt` и `skip.txt` (если есть),
   лог `/data/ps5-dash/*.log`; фото сводки при желании.
