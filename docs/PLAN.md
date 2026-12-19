# ps5-dash — план работы

Статус: черновик для обсуждения (2026-12-19). Кода приложения пока нет.

## 1. Резюме, цели, не-цели

ps5-dash — payload (ELF) для PS5 с jailbreak: встроенный HTTP-сервер отдаёт страницу-дашборд с плитками всех веб-сервисов консоли (Transmission, Payload Manager, Leonida, websrv, ftpsrv, klog…), у каждой ссылка и индикатор online/offline.

Цели:
- Автообнаружение: скан портов на консоли + идентификация по базе сигнатур; ручное добавление/правка плиток.
- Страница работает в браузере PS5 (D-pad, 1080p/4K) и на телефоне.
- Кастомизация (тема, акцент, размер плиток, группы, порядок, иконки, фон, язык, интервал опроса).
- Минимальный риск для консоли: только чтение, без патчей ядра, без записи вне своей папки.

Не-цели (v1): запуск/управление чужими payload'ами (это задача Payload Manager), прокси к сервисам, авторизация пользователей, HTTPS, скан других хостов LAN.

## 2. Что переиспользуем из существующих проектов

| Что | Откуда | Примечание |
|---|---|---|
| SDK ps5-payload-sdk v0.45 (закачка, кэш `.deps/`) | `~/ps5work/Transmission-PS5/scripts/deps.sh` (SDK_URL `ps5-payload-dev/sdk`) | v0.45 знает FW до 14.xx; версию держать одну на все проекты |
| Сборка + проверка импортов | `Transmission-PS5/build.sh`, `scripts/build-elf.sh`, `scripts/check-imports.sh`, `allowed-imports.txt` | Обязательно: loader отвергает ELF с лишними импортами |
| Встраивание файлов в ELF (asm incbin) | `Transmission-PS5/src/asm/` | Для статики (gzip) |
| Список процессов (sysctl KERN_PROC) | `Transmission-PS5/src/manager/procinfo.c` | Основа «что запущено» |
| Модель безопасности | `Transmission-PS5/docs/payload-safety-notes.md` | Песочницы нет, uid 0 — читать перед кодом |
| Payload API (порт 8084, `/api/v1/info`, `status`, `launch`) | `~/ps5work/ps5-payload-manager/PAYLOAD_API.md` | Интеграция M5; пример клиента на C там же |
| Формат каталога (`payloads.json`, `icons.json`) | `Transmission-PS5/payloads.json`, `PS5HomeScreenManager/payloads.json`, `ps5-payload-manager/CUSTOM_REPOSITORIES.md` | Публикуем ps5-dash в каталоге PM; иконки PNG ~128×128, WebP нельзя |
| Веб-сервер v2 + mobile-first UI + ярлык на главном экране | `~/ps5work/leonida-enhanced-edition/src`, README (порт 1986, `/api/shortcut`) | Идея ярлыка/иконки на home screen |
| Иконка на вкладке Media | `Transmission-PS5/src/icon-helper/`, `PS5HomeScreenManager/` | Опционально (M5) |
| i18n: `locales/en.strings` + `ru.strings` + Node-чекеры | `Transmission-PS5/locales`, `tools/` | Тот же формат, чекер полноты в CI |
| CI: build/tests/release workflows | `Transmission-PS5/.github/workflows/{build,tests,release}.yml`, `leonida…/payload-manager.yml` | Уже на checkout@v7, cache@v6, upload-artifact@v7, setup-node@v7 |
| Docker-образ SDK | `leonida…/build/Dockerfile`, `ps5-payload-manager/Dockerfile.sdk` | Для воспроизводимой сборки в CI |
| Мок-сервер фронта | `ps5-payload-manager/frontend/mock-server.js`, `serve.py` | Разработка UI без консоли |

## 3. Обнаружение сервисов

### (a) Скан портов
- Сканирует сам payload, `connect()` на `127.0.0.1` (без сети, без нагрузки на LAN). Неблокирующие сокеты + `poll`, до ~32 одновременно, таймаут 150–300 мс (localhost отвечает RST мгновенно).
- Режимы: «быстрый» — список известных портов (~50, <1 с); «полный» — 1–65535 (по ~64 параллельно ≈ 10–60 с), только по кнопке, с прогрессом.
- Безопасность: только TCP connect + немедленный close; не слать данные на неизвестные порты в полном режиме, кроме безопасного HTTP-probe (см. b). Не трогать порты отладчика/ядра (исключения в конфиге: 9020/9021 elfldr — connect без отправки данных, иначе можно «загрузить» мусор как ELF!).
- Сокеты, слушающие только на IP консоли (не на 0.0.0.0) — дополнительно пробовать её LAN IP (`getifaddrs`).
- Стартовый список портов (проверить на консоли): elfldr 9020/9021, Payload Manager 8084, Transmission 9091, Leonida 1986, websrv 8080, ftpsrv 2121 (не HTTP), klogsrv 3232, shsrv 2323, etaHEN 9090/… , ps5-dash сам (напр. 8008), HomeScreenManager — уточнить.

### (b) Идентификация
- Probe по открытому порту: `GET / HTTP/1.0` с таймаутом 1 с, читаем ≤16 КБ; извлекаем статус, `Server`, `<title>`, favicon; затем опционально пути из сигнатур (`/api/v1/info`, `/transmission/web/`, `/api/status`).
- Не-HTTP: читаем баннер 300 мс без отправки (FTP «220 …»). Сервисы без HTTP показываем как «сервис без веба» (скрыты по умолчанию).
- База сигнатур — JSON, встроена в ELF + обновляемая пользователем (`signatures.local.json`) и, позже, по URL из GitHub. Совпадение: порт (+), title/regex, header, путь+JSON-ключ; score, побеждает максимальный. Неопознанный HTTP → плитка «Unknown :port» с title.

### (c) Системные механизмы
- Список процессов (`sysctl KERN_PROC`) — работает, уже в Transmission. Даёт имена payload'ов (`ki_comm`), но не порты.
- Сокеты процесса: FreeBSD `KERN_PROC_FILEDESC` / `net.inet.tcp.pcblist` — на PS5 **не проверено**, могут быть урезаны; проверить спайком в M3 (если работает — порт→процесс без скана).
- Payload Manager API: даёт установленные копии и версии по catalog id, но не порты и не общий список «что запущено» (API level 1). Использовать как обогащение: версия/обновление/кнопка «Запустить» для offline-плиток известных payload'ов.
- Файлы: `/data/…` папки payload'ов (`/data/Transmission`, PM-хранилище) — эвристика «установлено», хрупко.
- Вывод: основной механизм — скан+сигнатуры; процессы и PM — обогащение. Kernel-хаки не нужны и не делаем.

### (d) Ручной режим
Добавить/править/удалить плитку: имя, URL (host/port/path, можно внешний), иконка, группа, проверка статуса (http/tcp/none). Найденные сканом плитки можно «закрепить», переименовать, скрыть.

Приоритет: ручные плитки + статус (M2) → быстрый скан+сигнатуры (M3) → процессы/PM/полный скан (M5).

## 4. Архитектура

- Payload на C (SDK, clang, как Transmission/Leonida). Альтернативы (Python/Node на консоли) не годятся. Один ELF, без доп. процессов; single-instance по lock-порту.
- HTTP-сервер: свой минимальный на `poll` (или взять из Leonida web server v2 — оценить код в M1); keep-alive не обязателен; лимиты на размер запроса.
- Порт: 8008 по умолчанию (уточнить, нет ли конфликтов), настраивается.
- REST API (`/api/v1`):
  - `GET info` — версия, FW, IP, uptime.
  - `GET tiles`, `PUT tiles` (весь список, с ревизией), `POST tiles`, `PATCH/DELETE tiles/{id}`.
  - `GET status` — статусы всех плиток (кэш сервера); `GET events` — SSE с изменениями.
  - `POST scan?mode=quick|full`, `GET scan` — прогресс/результаты; `POST scan/accept`.
  - `GET/PUT settings`; `GET signatures`; `GET/POST backup` (экспорт/импорт JSON).
  - `GET icon/{name}` — встроенные иконки; `POST icons` — загрузка своей (≤256 КБ PNG/SVG).
- Хранение: `/data/ps5-dash/config.json` (+ `config.json.bak`, атомарная запись tmp+rename, `schema_version` и миграции), `icons/`, `signatures.local.json`, `log.txt` с ротацией.
- Health-check делает **сервер** (TCP/HTTP к 127.0.0.1, интервал из настроек, по умолчанию 15 с; параллельно, таймаут 1 с). Браузер не может: CORS/no-cors даёт только opaque-ответы, разные порты = разные origin. Внешние URL (не консоль) — сервер тоже проверяет.
- Доставка статусов: SSE (`EventSource` есть в WebKit PS5 — проверить) с fallback на polling `GET status`.
- Статика: собранные `index.html/app.js/app.css` (gzip) встраиваются в ELF через incbin; `Content-Encoding: gzip`, ETag. Dev-режим: отдавать из `/data/ps5-dash/www`, если папка есть.

## 5. Фронтенд

- Vanilla JS (ES2017, без транспайлера в runtime) + CSS; сборка esbuild (target `safari12`) → один бандл; без фреймворков, бюджет ≤60 КБ gz.
- Совместимость WebKit PS5 (~Safari 12–13 по UA, проверить на консоли): grid и flex — да, CSS variables — да, `gap` у flex — нет (использовать margin), `aspect-ratio`/`:has`/container queries — нет, `?.`/`??` — нет (транспилировать), `fetch`/Promise — да. Тест-страница фич в M1 на реальной консоли.
- D-pad: браузер PS5 двигает курсор-указатель; делаем свою spatial-навигацию (стрелки/Enter/Escape → геометрический поиск ближайшего фокусируемого элемента), крупный видимый фокус, Gamepad API — опционально, проверить.
- Адаптивность: сетка `repeat(auto-fill, minmax(var(--tile), 1fr))`; ТВ: крупный шрифт, overscan-отступы 5%, `rem` от ширины; телефон: 2 колонки, нижние кнопки; 4K = масштаб через `devicePixelRatio`.
- Дизайн: минимализм, карточки с иконкой, именем, хостом:портом, точкой статуса (зелёный/серый/жёлтый «проверяется»); тёмная/светлая/авто, акцент (палитра + свой hex), фон (цвет/градиент/загруженное изображение), размеры S/M/L, группы со сворачиванием, drag-and-drop на телефоне и режим «переместить» кнопками на PS5.
- Иконки: встроенный набор SVG (монохромный, под акцент) + иконки известных payload'ов из сигнатур + загрузка своих.
- i18n: `locales/en.json`, `ru.json` (ключи, проверка полноты в CI), выбор языка в настройках, автоопределение по `navigator.language`.

## 6. Модель данных (черновик)

```json
// config.json
{ "schema_version": 1, "rev": 12,
  "settings": { "theme": "dark|light|auto", "accent": "#4f8cff", "tile_size": "m", "lang": "ru",
    "background": {"type": "color|gradient|image", "value": "#101418"},
    "status_interval_s": 15, "show_offline": true, "show_unknown": false, "port": 8008,
    "scan": {"auto_quick_on_start": true, "extra_ports": [], "exclude_ports": [9020, 9021]} },
  "groups": [ {"id": "g1", "name": "Media", "order": 0, "collapsed": false} ],
  "tiles": [ {"id": "t1", "name": "Transmission", "url": "http://{host}:9091/transmission/web/",
    "icon": "builtin:transmission", "group": "g1", "order": 0, "hidden": false,
    "source": "manual|scan|pm", "signature": "transmission",
    "check": {"type": "http|tcp|none", "port": 9091, "path": "/", "expect": [200, 401]} } ] }
```
`{host}` подставляется браузером (IP, по которому открыта страница) — ссылки работают и на PS5, и с телефона.

```json
// signatures.json
{ "version": 1, "signatures": [ { "id": "transmission", "name": "Transmission", "icon": "transmission",
   "ports": [9091], "kind": "http", "path": "/transmission/web/",
   "match": [ {"probe": "/transmission/rpc", "status": 409, "header": "X-Transmission-Session-Id"} ],
   "pm_id": "transmission-ps5", "process": "transmission_d" } ] }
```
Статус (runtime, не хранится): `{ "id": "t1", "state": "online|offline|unknown", "latency_ms": 3, "checked_at": 1766180000 }`.

## 7. Этапы

| M | Объём | Приёмка | Тест на консоли | Размер |
|---|---|---|---|---|
| M0 каркас | структура репо, deps.sh (SDK v0.45), build.sh, check-imports, hello-ELF, CI build+release (actions актуальных версий), LICENSE, README | CI зелёный, ELF как артефакт | ELF грузится через 9021/PM, пишет лог | S |
| M1 сервер+статика | HTTP-сервер, incbin статики, `/api/v1/info`, lock-порт, лог, страница проверки фич браузера | страница открывается с PS5 и телефона, 50 параллельных запросов без падений | открыть в браузере PS5; feature-report сохранить в docs | M |
| M2 ручные плитки+статус | config.json (атомарно, миграции), CRUD API, health-checker, SSE/polling, UI сетки, D-pad навигация, добавление/правка, en/ru | плитки сохраняются после перезапуска; статус меняется ≤интервала+1 с после старта/остановки сервиса | остановить/запустить Transmission, смотреть точку | L |
| M3 скан+идентификация | быстрый/полный скан, probe, signatures.json (≥10 сервисов), UI «найдено», спайк pcblist/filedesc | известные сервисы распознаются, полный скан не роняет консоль и сервисы | прогон с 4–5 запущенными payload'ами | M–L |
| M4 кастомизация | темы/акцент/фон/размеры/группы/порядок/иконки/язык/интервал, экспорт/импорт | все настройки применяются без перезагрузки, работают на ТВ и телефоне | проверка на ТВ 1080p/4K и телефоне | M |
| M5 интеграции/релиз | PM API (версии/launch), процессы, ярлык/иконка на home screen (опц.), запись в payloads.json/icons.json, docs, CHANGELOG | релиз в каталоге PM, установка из PM работает | установка «с нуля» через PM | M |

Параллельно (отдельные `git worktree`, каждый — свой PR на main): после M0 — фронтенд (на мок-сервере Node) ‖ C-сервер (M1); в M3 база сигнатур и UI «найдено» ‖ сканер на C; M4 почти целиком фронт ‖ M5 интеграции на C.

## 8. Риски и открытые вопросы

Риски: урезанный WebKit (решается feature-тестом в M1); probe в «чувствительные» порты (elfldr, отладчики) — только исключения и connect без данных; нагрузка полного скана; конфликт порта; размер ELF (статика gzip, ≤1 МБ); различия FW.

Вопросы к пользователю:
1. Порт по умолчанию для ps5-dash (предлагаю 8008)?
2. Нужен ли полный скан 1–65535 или хватает списка известных + свои порты?
3. Сканировать только саму консоль или ещё и LAN (NAS, роутер) как опцию в будущем?
4. Интеграция с Payload Manager: только показ версий или ещё кнопки «Запустить/Обновить» для offline-плиток?
5. Иконка/ярлык на главном экране PS5 (как Transmission/Leonida) — нужно в v1?
6. Какие сервисы обязательно в базе сигнатур на старте (список payload'ов, которые реально запускаешь)?
7. Нужна ли защита (PIN) на изменение настроек с телефона в LAN?
8. Лицензия: GPL-3.0-or-later (как Transmission-PS5, удобно брать код оттуда) или MIT?
9. Минимальная FW для поддержки и на какой консоли тестируем (devices.md не содержит PS5 — нужен IP)?
10. Языки помимо ru/en (uk, de)?
11. Фон-картинка: только загрузка своей или ещё встроенные?

## 9. Принципы репо

- PR на `main`, один PR на логическую группу, не стекать.
- Conventional Commits; `VERSION` вручную не правим — релизный workflow считает версию из коммитов (`feat:` minor, `fix:` patch, `feat!:` major).
- Коммиты от `xyzroe <i@xyzroe.cc>`; squash-merge `gh pr merge --squash --author-email i@xyzroe.cc`.
- Workflows только на актуальных major actions (не Node 20): checkout@v7, cache@v6, upload-artifact@v7, setup-node@v7 — перед правкой сверять через `gh api repos/actions/<name>/releases/latest`.
- Лицензия: предлагаю GPL-3.0-or-later (переиспользование кода Transmission-PS5).
- Каждая фича — с тестами (unit для парсеров/сигнатур на хосте, page-тесты фронта на мок-сервере); на консоли проверять перед релизом и честно писать, что проверено.
