# M2 — ручная проверка владельцем (PS5 12.60 + телефон): обнаружение + ярлык

ELF: `build/ps5-dash.elf` (sha256 в отчёте агента). Загрузка как обычно (elfldr :9021 / Payload Manager).
Лог: `/data/ps5-dash/log/ps5-dash.log`; найденное: `/data/ps5-dash/state.json`; диагностика: Настройки → Система.
Важно: все проверки/ссылки идут на **IP интерфейса консоли**, не на 127.0.0.1 (в логе строка `netif: <IP> (<имя>)`).

## Адрес интерфейса
- [ ] В логе `netif: 192.168.x.y (eth0|wlan0…)`, не `loopback fallback`. Уведомление при старте — с этим IP.
- [ ] Настройки → «Обнаружение» → «Адрес консоли» = тот же IP. Ссылки плиток в браузере консоли (страница открыта
      через ярлык) ведут на `http://<IP>:<порт>/`, а не на 127.0.0.1.
- [ ] Rest mode → выход (или смена сети/IP): через ≤10 с в логе новый `netif:`, ярлык переписан (см. ниже), плитки снова online.
- [ ] В Payload Manager/логе сервисы Transmission, Leonida, HSM, PM, web-file-mgr опознаются (имя процесса из S1 даёт +1 к сигнатуре).

## Перед тестом (один раз) — старые копии
- [ ] Сборки до fix-shortcut-lock называются в списке процессов `payload.elf` и их нельзя безопасно отличить от чужих
      payload'ов (в отчёте 12.60 таких было 5, три в состоянии STOP). **Перезагрузите консоль** (или завершите эти
      `payload.elf` через менеджер процессов Payload Manager), затем заново загрузите нужные payload'ы и наш ELF.
- [ ] В Payload Manager → «Active Processes» наш процесс называется `ps5-dash.elf` (probe — `ps5-dash-probe.elf`).

## Single-instance (один экземпляр, тот же порт)
- [ ] Загрузить `ps5-dash.elf` → уведомление `http://<IP>:10000/` (без «port busy, fallback»).
- [ ] Загрузить его же ещё раз → уведомление снова с **:10000**, в логе `instance: ... port 10000 taken after N ms`;
      в списке процессов ровно один `ps5-dash.elf` (старый завершён, не висит на 10001+).
- [ ] Загрузить `ps5-dash-probe.elf` поверх `ps5-dash.elf` и наоборот — каждый раз одна копия, порт 10000.
- [ ] Порты 10001–10009 закрыты (`http://<IP>:10001/` не отвечает).
- [ ] (по желанию) Занять 10000 чужим сервисом → наш уходит на 10001 и уведомляет; освободить 10000 → в течение ~3 с
      в логе `instance: base port 10000 is free again`, уведомление «moved to …:10000», ярлык переписан на 10000.

## Ярлык на главном экране (DASH10000)
- [ ] После загрузки в логе `shortcut: AppInstallAll (no TitleDir on this firmware) -> 0x00000000` и
      `shortcut: DASH10000 registered, deeplink http://<IP>:10000/`. Регистрация может идти до ~40 с (AppInstallAll
      перерегистрирует все папки /user/app) — система и HTTP не должны подвисать.
- [ ] На главном экране появилась иконка «PS5 Dash» (временная). Иконки других приложений (Leonida, Transmission,
      HSM…) на месте.
- [ ] Иконка открывает панель (deeplink `http://<IP>:<порт>/`, НЕ 127.0.0.1). В Настройках «Иконка на главном экране:
      установлена — http://<IP>:10000/».
- [ ] probe: S6 create → PASS (`method: install_all`, `install_rc: 0`, `deeplink_ip` = IP интерфейса); S6 open → PASS
      (панель открывается из кода); S6 remove → PASS, иконка исчезла. Затем пройти недостающие S3/S4/S5 с консоли
      (страница открыта через ярлык) и снова «Скачать отчёт».
- [ ] Повторная загрузка ELF: в логе **нет** новой регистрации (идемпотентность, состояние «установлена (актуальна)»).
- [ ] Смена IP (другая сеть/DHCP) или порта → param.json переписан и зарегистрирован заново.
- [ ] Кнопка «Переустановить» — регистрируется заново, без ошибок. Если ошибка — текст `install 0x…` в Настройках + лог.
- [ ] Если система «подвисла» при создании ярлыка — сообщить (состояние `timeout`, `hung: true`; HTTP должен отвечать).

## Сканирование (быстрое)
- [ ] Запустить известные сервисы (ftpsrv 2121, Payload Manager 8084, klogsrv 3232, Transmission/другие из сторов).
- [ ] Через ≤60 с (или кнопкой «Сканировать») они появились плитками с меткой «НОВОЕ»; имя из сигнатуры.
- [ ] Кнопка «Сканировать» крутит иконку, по окончании тост «Найдено новых сервисов: N» (если были новые). Быстрый скан ≤3 с (в логе `quick scan … ms`).
- [ ] **elfldr не получил мусор**: после сканов elfldr (9020/9021) работает как прежде, никаких «битых ELF»/падений.
      Порты 9020/9021/3232/9081/9090/47991 только подключаются (в логе нет HTTP-проб к ним).
- [ ] Остановить сервис → его плитка через ~5–10 с offline; не закреплённая и не виденная 24 ч уходит в «Неактивные».
- [ ] FTP-плитка: ссылка `ftp://<IP>:2121/` (на консоли не откроется — это ожидаемо; с ПК/телефона — клиентом).

## Закрепление и «Неизвестный сервис»
- [ ] Настройки → «Показывать неизвестные сервисы: Да» → появляются плитки «Неизвестный сервис :порт» (пунктир). «Нет» — скрыты.
- [ ] Режим правки (карандаш) → нажать найденную плитку → «Закреплено». Плитка остаётся после перезапуска и при offline.
- [ ] Меню плитки (контекстное/F2): у найденной — «Закрепить» вместо «Изменить/Удалить».

## Полный скан (по кнопке)
- [ ] Настройки → «Обнаружение» → «Полный скан» → подтверждение → прогресс «Полный скан N% · найдено M» в Настройках и на кнопке.
- [ ] Длительность ≤60 с, консоль/игры не тормозят заметно, HTTP-панель отвечает во время скана.
- [ ] Сервис на нестандартном порту найден (как «Неизвестный» или по title/Server сигнатуры).

## Уровень A'
- Отклонён по факту (S2 FAIL на 12.60), опция `discovery-filedesc` удалена; `scan.filedesc` всегда `off`. Проверять нечего.

## Телефон
- [ ] С телефона по `http://<IP>:10000/` всё то же: плитки, скан, закрепление; ссылки ведут на IP консоли.

## fix-shortcut-2: single instance on 12.60, probe without S7, PS5 key map
Before the test: restart the console once (copies stuck from earlier builds - `payload.elf` / `ps5-dash-probe.elf`
stat 4 - only go away with a restart).
1. Send `ps5-dash-probe.elf`, then `ps5-dash.elf` (no restart in between). Expected: the second takes port 10000
   (notification without "fallback"); in the process list (Payload Manager / S1) only `ps5-dash.elf` is left.
   Send `ps5-dash.elf` again: same port, still one copy.
2. Log `/data/ps5-dash/log/ps5-dash.log` - lines to look for:
   `shutdown request to port 10000 -> 202`, `port 10000 free N ms after the shutdown request` (normal path),
   `peer pid N before/500 ms after/2 s after SIGKILL: gone | still present, ppid P stat S ...`.
   If a line says `still there STOPPED after SIGKILL` - that copy has a thread stuck in a system call; it stays until a
   restart, the new copy uses a fallback port and moves back to 10000 when it frees.
3. Port held by something that is not a named copy (old build as `payload.elf`): it is NOT killed; notification
   "port 10000 busy (old copy, e.g. payload.elf?) - restart the console", notice on the page; back to 10000 later.
4. Probe: S7 is gone, "Run all" does not bring the payload down. S4: on "✕ Cross" press Cross - the row shows
   PASS "click on BUTTON" (Cross sends no key, only a click).
5. Dashboard with the controller: ✕ opens a tile; □ (F2) tile menu -> Move, D-pad, ✕ finishes the move (does not open
   the tile); ○ back; Options (F3) is left to the browser (ux3); L1/R1 jump between tile groups.
Send: the log file (or GET /api/v1/diag) and a photo/list of the processes if two copies are left.

## fix-nav-config (после 189170e): навигация, конфиг, сканер
- [ ] ○ на главной без открытых окон: браузер уходит назад / закрывается, как в других приложениях.
- [ ] ○ закрывает по очереди: диалог/меню → режим «Переместить» → режим правки → страница настроек; после
      этого следующий ○ снова у браузера. Открытие/закрытие настроек не добавляет шагов «назад».
- [ ] Стрелками на плитку, ✕ — открывается именно выделенная плитка (курсор браузера может стоять где угодно).
      Так же в меню плитки, диалогах, выборе файла, ползунках (кнопки − / +).
- [ ] Курсор браузера (если его двигать стиком) — клик идёт туда, где курсор; стрелка снова включает режим фокуса.
- [ ] Закрепить найденный неизвестный TCP-сервис (например :9050): плитка появляется, после перезапуска
      payload все закреплённые плитки на месте. Старый сломанный config.json (плитка без url) при загрузке:
      плохая плитка выброшена/починена, остальные остались, рядом `config.json.broken`, уведомление в UI.
- [ ] В логе нет `unk:10000…10009` и `unk:41800/51413`; другая живая копия ps5-dash видна как
      «ps5-dash (другая копия)» только при включённом показе неизвестных.
- [ ] Быстрый скан в логе `discovery: quick scan ... ms` — не больше ~3000 мс.
- [ ] После отвала Wi-Fi в логе `discovery: no network ..., quick scan skipped` (вместо скана loopback);
      после возврата сети — `netif: <IP>`, ярлык и ссылки снова на IP.
