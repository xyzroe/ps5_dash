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
| H6 | интерфейсы: up/running, MTU, RX/TX байты/пакеты/ошибки (смещение SDK + 24 Б, проверяется по `raw_u64`) | getifaddrs/if_data |
| H7 | все OID sysctl с temp/therm/fan/volt/power/freq/clock/usb/bluetooth/battery/sensor/gpu/smu/icc/sce… (≤400) | |
| X1 ⚠ | SoC-сенсоры 1..7, `sceKernelGetCurrentFanDuty(uint16_t*,uint64_t*)`, `sceKernelGetSocPowerConsumption(void*)`, `sceKernelGetSocClock(uint32_t*)`, `sceKernelGetCpuCoreClock(int*)`, `sceKernelGetCpuUsageAll(int*,int*)`, `sceKernelIccGetPowerOperatingTime`, `sceKernelIccGetPowerNumberOfBootShutdown` — сырые u32-массивы | неофициальные сигнатуры: Marice/ps5-exporter, X1NONs/PrefBar, strongt1me/ps5-cooling-system-center-pro, aloksaurabh/elf-arsenal |
| X2 ⚠ | NVMe SMART: `open(/dev/nvmeN, O_RDONLY)` + `NVME_PASSTHROUGH_CMD` GET LOG PAGE 0x02 (температура, % износа, часы, записано, unsafe shutdowns, media errors) | SDK `dev/nvme/nvme.h` |
| H8 | температуры: CPU + SoC-сенсоры 0..15 (у каждого индекса свой маркер) | `sceKernelGetCpuTemperature`, `sceKernelGetSocSensorTemperature(int,int*)` |
| H9 | вентилятор: duty 0..1024 → % | `sceKernelGetCurrentFanDuty(uint16_t*,uint64_t*)` |
| H10 | мощность: рельсы {мВт,мВ,мА} → Вт/В/А; `total_w` = рельсы 0+1, `peak_w` = рельсы 2+3 (максимумы, см. HW-FINDINGS.md), проверка P=V·I, сырые 28 слов | `sceKernelGetSocPowerConsumption(void*)` (1 арг., ядро пишет 0x70 Б) |
| H11 | частоты: все ненулевые домены SoC (20 = GPU, 23 память, 24 fabric), МГц по ядрам | `sceKernelGetSocClock(uint32_t*)`, `sceKernelGetCpuCoreClock(int*)` |
| H12 | нагрузка ЦП: 16 линий, 2 замера через 1 с по idle-потокам (`SceIdleCpuN`, 13 = `SceIdleCpuRv`) | `sceKernelGetCpuUsage(buf[3072×40],int*)`, `sceKernelGetThreadName` |
| H13 | версия ПО (user-space) и ядра (BCD), форма корпуса, модель, время загрузки, аптайм | `sceKernelGetSystemSwVersion`, `kernel_get_fw_version`, `sceKernelGetBasicProductShape`, `kern.boottime` |
| H14 | память: direct/flexible (+configured), swap, wired vm0/vm10 | `sceKernelConfiguredFlexibleMemorySize`, `vm.swap_*`, `vm.stats.vm{0,10}.v_wire_count` |
| H15 | ICC: питание USB/BD, наработка (с), включения/выключения, `GetCountTime` | `sceKernelIccGet{USB,BD}PowerState(uint8_t*)`, `…PowerOperatingTime`, `…PowerNumberOfBootShutdown(u32[])`, `…GetCountTime(u32[])`; первое слово ответа — 0 |
| H16 | процессы по имени (CPU-с, RSS, экземпляры, топ-30), игра на переднем плане (title id), количество приложений и скриншотов/видео (без имён) | kinfo_proc, `sceKernelGetAppInfo(pid,buf)` +0x10 |
| X3 ⚠ | FPS: 2 чтения счётчика флипов через 1 с, только если игра на переднем плане | `ioctl(/dev/dce, 0x80308217, {0x10000000A, 0x8000000000, out})` +8 |
| X4 ⚠ | page tables CPU/GPU | `get_page_table_stats(0, 1/2, &total, &free)` |
| X5 ⚠ | доп. геттеры с неизвестной раскладкой (сырые слова): термо-алерт, причина включения, CP/Cpumode/UniversalMode, версия ICC (Floyd), время ICC, heap, I/O (`GetBioUsageAll`), `GetCpuUsageAll`, `GetCpuUsageProc` | см. docs/HW-SOURCES.md |

Раунд 2 повторяет всё, что читают ps-export-bridge и ps5-exporter, их методами (таблица и различия: `docs/HW-SOURCES.md`).
Буферы вывода раунда 2 лежат в конце mmap-области перед PROT_NONE guard-страницей: если вызов пишет больше ожидаемого,
он падает (маркер → skip), а не портит память.

## Живые значения и временной ряд
Карточка «Живые значения»: опрос `GET /probe/hw/api/live?since=N` раз в 2 с (XHR, без SSE: проще для старого WebKit),
спарклайны (canvas 2D, последние 300 замеров ≈ 10 мин): CPU °C, SoC0 °C, вентилятор %, нагрузка ЦП %, мощность Вт,
GPU МГц, FPS. Сэмплер работает только когда включён («Включить (10 мин)», `POST /probe/hw/api/live?on=1&min=10`) или идёт
запись (`?record=N`, 1..240 мин → строки в `/data/ps5-dash/probe-hw/series.csv`). FPS в live — только с флажком (эксп.).
Каждый вызов в live — маркер `live:<функция>`; весь замер с таймаутом 4 с; зависание → live выключается, вызов в skip.
Вызов, упавший в шаге (например `sceKernelGetCurrentFanDuty`), в live тоже не вызывается.
Экспорт: `/probe/hw/series.csv` (окно в памяти, до 600 замеров = 20 мин), `/probe/hw/series.csv?file=1` (запись),
отчёт JSON — раздел `hw` (`schema:2`, `live`).

Все sce* резолвятся во время работы (`ps5_dsym` по libkernel_sys/libkernel/libkernel_web) — новых импортов нет
(`make check-imports`). Отсутствующий символ → `"missing":true`, не вызов.

## Не реализовано / ограничения
- ATA SMART для USB-дисков (SAT через CAM) — нет; X2 только сообщает наличие `/dev/xpt0`, `/dev/pass*`.
- GPU: нагрузки нет (GNM/AGC не трогаем); частоты GPU — только сырые домены `sceKernelGetSocClock` (X1, по
  данным сообщества gfx ≈ слово 20).
- Wi-Fi RSSI, батарея DualSense, список BT/USB-устройств: отдельного безопасного API нет; что есть в sysctl — в H7/H2.
- `sceKernelGetHwSerialNumber`, OpenPsId, MAC, IP не вызываются/не собираются; в sysctl значения с serial/uuid/
  psid/mac/ether/hostname/ident… → `<masked>`, MAC/IPv4 в тексте → `x`.

## Порядок для владельца (PS5 12.60), раунд 2
Безопасные → экспериментальные. После каждого падения: перезапустить ELF, открыть `/probe` (вверху «Прошлый запуск упал
на вызове …» — он уже в skip), продолжить с того же места.
1. Запустить `ps5-dash-probe.elf`, открыть `http://<PS5>:<порт>/probe`, блок «Железо и нагрузка».
2. «Собрать всё железо» (H1–H16, ~2,5 мин). Проверить в сводке: температуры, вентилятор %, мощность, GPU МГц, линии ЦП.
3. «Живые значения» → «Включить (10 мин)»: значения обновляются раз в 2 с, спарклайны растут (проверить с D-pad и с телефона).
4. Запустить игру, вернуться на страницу (с телефона/ПК): H16 → `foreground_title`; затем X3 (двойное нажатие) → FPS.
   Если X3 прошёл — включить флажок «FPS» в живых значениях.
5. «Записать 15 мин» (флажок FPS по желанию), поиграть, затем «CSV (запись)».
6. X4, затем X5 (в меню и ещё раз в игре — для расшифровки сырых слов), X1/X2 из раунда 1 при желании.
7. Прислать: `probe-report.json` («Скачать отчёт»), `probe-hw-series.csv` (запись), `inflight.txt`/`skip.txt` (если есть),
   лог `/data/ps5-dash/*.log`; что показал индикатор/вентилятор (на слух) во время записи.

## Порядок для владельца (раунд 1, справочно)
1. Запустить `ps5-dash-probe.elf`, открыть `http://<PS5>:<порт>/probe`, блок «Железо и нагрузка».
2. «Собрать всё железо» (H1–H16). Если payload упал — перезапустить ELF, открыть
   страницу: вверху блока будет «Прошлый запуск упал на вызове …»; снова «Собрать всё железо».
3. Скачать `sysctl.txt` и `probe-hw.json` (или общий «Скачать отчёт» — там раздел `hw`).
4. Только потом X1 (двойное нажатие), затем X2. При падении — перезапуск и повтор (упавший вызов пропустится).
5. Прислать: `probe-report.json`, `sysctl.txt`, `/data/ps5-dash/probe-hw/inflight.txt` и `skip.txt` (если есть),
   лог `/data/ps5-dash/*.log`; фото сводки при желании.
