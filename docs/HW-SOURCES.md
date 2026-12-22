# HW sources: что и как читают ps-export-bridge / ps5-exporter и что из этого у нас (probe, раунд 2)

> После прогона на 12.60 часть трактовок ниже уточнена: сумма рельс, раскладка ICC, `if_data` — см. `docs/HW-FINDINGS.md`.

Изучено (клоны вне репо, 2026-12-21):
- **PEB** = [corgan2222/ps-export-bridge](https://github.com/corgan2222/ps-export-bridge), `src/collect/*.c`, `src/main.c`.
- **PE** = [Marice/ps5-exporter](https://github.com/Marice/ps5-exporter) — предшественник PEB (тот же автор, PEB README:418),
  `src/{metrics,sensors,cpuload,fps,optional,probe}.c`. Коллекторы почти идентичны PEB (диф по вызовам ниже).
Оба проекта — GPL (по README GPL-3.0-or-later), как и мы; владелец разрешил переиспользование с указанием авторства →
`THIRD_PARTY_NOTICES.md`. Код мы написали сами, по их описаниям (сигнатуры, размеры буферов, единицы, диапазоны).

## Как они резолвят и защищаются
| | PEB / PE | У нас |
|---|---|---|
| Символы | SDK-стабы для «известных» (CpuTemperature, SocSensorTemperature, CpuFrequency, HwModelName, SystemSwVersion, DirectMemory) — прямые импорты; остальное `optional.c`: `kernel_dynlib_dlsym(pid, 0x1 libkernel, name)`, затем `kernel_dynlib_resolve(nid_encode(name))`, кэш | всё через `ps5_dsym` (libkernel_sys/libkernel/libkernel_web) во время работы; новых импортов нет (`make check-imports`) |
| Защита от падений | диапазонные проверки значений; для GetCpuUsage и /dev/dce — буфер в mmap с guard-страницей; FPS — только если игра на переднем плане, backoff 5→20 с | то же + каждый буфер вывода в конце RW-области перед PROT_NONE guard-страницей, маркер `inflight.txt` (fsync) перед КАЖДЫМ вызовом, skip-список после падения, каждый шаг в потоке с таймаутом, live — таймаут 4 с на замер, зависание → стоп + skip |
| Периодичность | метрики — на каждый scrape Prometheus; CPU-load поток раз в 2 с; FPS поток раз в 1 с | шаги — по кнопке; live — раз в 2 с только пока открыта/включена страница (10 мин) или идёт запись |

## Метрика → у них → у нас
Строки PEB = `src/collect/<файл>:<строка>`, PE — тот же код в `src/<файл>` (если не отмечено).

| Метрика | Как читают (PEB) | Тип / единицы / проверка | У нас |
|---|---|---|---|
| Температура CPU | `sceKernelGetCpuTemperature(int*)` metrics.c:79 | °C, -100..200 | H1, **H8**, live |
| Температуры SoC | `sceKernelGetSocSensorTemperature(int idx, int*)` idx 0..15, metrics.c:87 | °C, -100..200 | **H8** (0..15, каждый индекс — свой маркер), live; раньше X1 1..7 |
| Частота CPU | `sceKernelGetCpuFrequency(void)->long` metrics.c:100 | Гц | H1 |
| Частоты ядер CPU | `sceKernelGetCpuCoreClock(int* mhz[16+])` sensors.c:134 | МГц/ядро, 1..10000 | **H11**, live (ядро 0) |
| Частота GPU и домены SoC | `sceKernelGetSocClock(uint32_t* [64])` sensors.c:118; домен 20 = GPU (900 меню / ~2150 игра), 23 memory, 24 fabric (имена drakmor/ps5-hwinfo) | МГц, 26 доменов | **H11** (все ненулевые домены), live (GPU) |
| Вентилятор | `sceKernelGetCurrentFanDuty(uint16_t* duty, uint64_t* chassis)` sensors.c:45 (drakmor/fan_target) | duty 0..1024 → ratio | **H9**, live (%) |
| Мощность | `sceKernelGetSocPowerConsumption(void*)` ОДИН аргумент, ядро всегда пишет 0x70 байт (меньший буфер вешал консоль в ps5upload); 8 рельс {мВт, мВ, мА} + aux sensors.c:70 | Вт/В/А; рельса валидна при ≤400 Вт, ≤3 В, ≤400 А и ≠0; total = Σ мВт | **H10** (рельсы + проверка P=V·I + сырые 28 слов), live (сумма, рельса 0 = GPU) |
| Нагрузка CPU | `sceKernelGetCpuUsage(entries, int* count)` записи {pid,tid,user tv,sys tv} 40 Б, место на 3072; idle-потоки по имени `sceKernelGetThreadName(tid, char[64])`: `SceIdleCpuN`, линия 13 = `SceIdleCpuRv`; load = 1 − Δidle/Δwall cpuload.c:107 | доля 0..1 на 16 линий | **H12** (2 замера через 1 с), live (средняя + по линиям); H3 — `kern.cp_times` (кросс-проверка) |
| FPS игры | `ioctl(open("/dev/dce",O_RDWR), 0x80308217 (fallback sign-ext.), {selector 0x10000000A, mask 0x8000000000, out})`, счётчик флипов u64 по смещению 8; только при игре на переднем плане (eboot.bin + AppInfo) fps.c:66–160 | кадры/с, ≤240 | **X3** (эксп.), live по флажку «FPS» |
| Запущенная игра | kinfo_proc `eboot.bin` → `sceKernelGetAppInfo(pid, out[128])`, title id по +0x10 metrics.c:380 | строка 9 симв. | **H16** `foreground_title` (title id — не идентификатор консоли) |
| Модель | `sceKernelGetHwModelName(char*)` | CFI-… | H1, H13 |
| Версия ПО | `sceKernelGetSystemSwVersion(blk 0x28: u32 size, строка с +8)` + `kernel_get_fw_version()` BCD 0x13600007 → 13.60 (чейны подменяют первое) metrics.c:417 | строка | **H13** (обе) |
| Форма корпуса | `sceKernelGetBasicProductShape(int*)` (объявлен, PE probe.c:110) | int | **H13** |
| Аптайм | sysctl `{CTL_KERN, KERN_BOOTTIME}` metrics.c:114 | с | H3, **H13** |
| Direct memory | `sceKernelGetDirectMemorySize()`, `sceKernelAvailableDirectMemorySize(0,total,0,&start,&largest)` metrics.c:129 | байты | H4, H14 |
| Flexible memory | — (PE probe: `sceKernelAvailableFlexibleMemorySize`, `sceKernelConfiguredFlexibleMemorySize(size_t*)`) | байты | H4 + **H14** (configured) |
| Swap, wired | `vm.swap_total`, `vm.swap_avail`×16 КБ, `vm.stats.vm0/vm10.v_wire_count`×16 КБ (vm.stats.vm.* на 13.60 отказ) metrics.c:161 | байты | **H14**; H4 (`vm.stats.vm.*`) |
| Page tables | `get_page_table_stats(vm 0, type 1 cpu / 2 gpu, &total, &free)` metrics.c:171 | шт. | **X4** (эксп.) |
| ФС / хранилище | `getmntinfo(MNT_NOWAIT)`, без devfs/nullfs/tmpfs/procfs; size/avail/free metrics.c:197 | байты | H5 (`getfsstat` через dsym + statvfs) |
| Игры (библиотека) | `/user/app`, `/system_data/priv/appmeta` (имена, арт) main.c | — | **H16**: только количество записей |
| Скриншоты/видео | `/user/av_contents/*` (captures.c) | — | **H16**: число файлов и байты, без имён |
| USB/BD питание | `sceKernelIccGetUSBPowerState(uint8_t*)`, `…BDPowerState(uint8_t*)` sensors.c:156 | 0/1 | **H15** |
| Наработка, циклы | `sceKernelIccGetPowerOperatingTime(uint64_t*)` с, `…PowerNumberOfBootShutdown(uint64_t*)` sensors.c:173 | с / шт. | X1 (сырые) → **H15** (декод) |
| Процессы | sysctl `{KERN_PROC, KERN_PROC_PROC}`, шаг = `ki_structsize`, агрегат по имени: Σ`ki_runtime`, Σ`ki_rssize`×16 КБ metrics.c:333 | с / байты | H3 (топ по Δ), **H16** (по имени, топ-30) |
| Сеть: счётчики | getifaddrs/if_data — у PEB ВЫКЛЮЧЕНО (раскладка if_data не совпадает, счётчики «малые») metrics.c:241 | — | H6 (читаем, проверить на консоли!) |
| Сеть: IP/MAC/MTU | getifaddrs + SIOCGIFMTU metrics.c:259 | — | НЕ повторяем IP/MAC (приватность); MTU есть в H6 |
| Трофеи, PSN, playtime (sl2_log.db), уведомления, запуск/выключение | trophies.c, psn*.c, playtime.c, power.c | — | НЕ делаем: данные аккаунта / не чтение железа |
| ShadowMountPlus, GTA6-статы | HTTP 127.0.0.1:10101, mdbg чтение памяти игры | — | вне задачи |

### Различия PEB ↔ PE (кросс-проверка)
- PE `probe.c` (dev-only) объявляет `sceKernelGetSocPowerConsumption(uint64_t* out, double reserved)` — с лишним double
  (наш X1 раунда 1 звал так же); PEB — один аргумент. Аргумент в xmm0 на вызов не влияет; H10 зовёт с одним.
- FPS: PE опрашивает /dev/dce без проверки «игра на переднем плане»; PEB добавил её после краха ядра на 12.20 (CFI-1216A)
  с приостановленной игрой. У нас — вариант PEB.
- PE probe дополнительно: `sceKernelGetCpumode(void)->int`, `sceKernelGetUniversalMode(int*)`, `sceKernelGetCpuUsageProc(pid, buf, int*)`,
  `sceKernelIccGetThermalAlert` (на 13.60 не экспортирован — их payload не стартовал из-за прямого импорта; у нас dlsym → `missing`).
  Всё это в **X5**.
- `sceKernelGetCpuUsageAll` (PE v0.2.0) на 13.60 → 0x80020016; у нас остаётся в X1/X5 для сравнения на 12.60.
- Кросс-проверки в отчёте: мощность P=V·I по каждой рельсе (`p_eq_vi`); нагрузка H12 (idle-потоки) vs H3 (`kern.cp_times`);
  частота CPU H1 vs H11; аптайм H3 vs H13; версия ПО user-space vs ядро.

## Сверх их набора (у нас)
- **X2** NVMe SMART (температура SSD, износ %, часы, записано, unsafe shutdowns, media errors) — раунд 1.
- **X5** только-чтение геттеры из стабов SDK v0.50 (сигнатуры неизвестны → два guarded-указателя, сырые слова, строки ≥5
  символов маскируются): `sceKernelIccGetThermalAlert`, `…IccIsThermalAlert` (флаги троттлинга/перегрева),
  `…IccGetPowerUpCause`, `…IccGetCPMode`, `…IccGetCountTime`, `…IccGetBootTimestamp`, `…IccGetFloydVersion` (версия ICC/EMC),
  `…IccGetBDDriveChuckingState`, `sceKernelGetCpumode`, `…GetCpumodeGame`, `…GetUniversalMode`, `…KernelHeapUsage`,
  `…GetBioUsageAll` (I/O накопителя), `…GetCpuUsageAll`, `…GetCpuUsageProc`.
- H2/H7: весь sysctl (датчики/USB/BT если есть).
- Live + CSV временного ряда + запись N минут (у них — только Prometheus/HA).
- Не вызываем намеренно: `sceKernelIccGetHwInfo`, `sceKernelGetMainSocId`, `sceKernelGetHwSerialNumber`, OpenPsId (могут
  содержать идентификаторы платы/чипа/консоли); `Icc*Log` (большие журналы); любые Set/Control/Notify/Indicator/Buzzer.

## Чего нет и почему
- Нагрузка GPU (%) — ни у кого нет безопасного источника (GNM/AGC-счётчики не трогаем); косвенно: рельса 0 (Вт) + частота GPU.
- Напряжения/токи по рельсам — есть (H10), но имена рельс кроме 0 — догадки сообщества.
- Wi-Fi RSSI, батарея DualSense, список USB/BT-устройств — публичного только-чтения API не нашли (H7 покажет, что есть в sysctl).
- ATA/SMART USB-дисков (SAT через CAM) — нет (риск ioctl к чужому устройству; X2 сообщает `/dev/pass*`, `/dev/xpt0`).
