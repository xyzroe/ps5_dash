# ps5-dash — план работы

Статус: v2 (2026-12-19), учтены решения владельца из `docs/DECISIONS.md`. Кода приложения пока нет.
Целевая прошивка: **12.60**. Порт по умолчанию: **10000**. Лицензия: **GPL-3.0-or-later**. Языки: ru + en.

## 1. Резюме, цели, не-цели

ps5-dash — payload (ELF) для PS5 с jailbreak: встроенный HTTP-сервер отдаёт страницу-дашборд с плитками всех веб-сервисов консоли (Transmission, Payload Manager, Leonida, websrv, ftpsrv, klog…), у каждой ссылка и индикатор online/offline.

Цели:
- Автообнаружение: скан портов на консоли + идентификация по базе сигнатур; ручное добавление/правка плиток.
- Страница работает в браузере PS5 (D-pad, 1080p/4K) и на телефоне.
- Кастомизация (тема, акцент, размер плиток, группы, порядок, иконки, фон, язык, интервал опроса).
- Минимальный риск для консоли: только чтение, без патчей ядра, без записи вне своей папки.

Не-цели (v1): собственный запуск/управление чужими payload'ами в обход Payload Manager (кнопки делаем только через PM API), прокси к сервисам, авторизация/PIN, HTTPS, скан других хостов LAN (только сама консоль).

## 2. Что переиспользуем из существующих проектов

| Что | Откуда | Примечание |
|---|---|---|
| SDK ps5-payload-sdk v0.50 (закачка, кэш `.deps/`) | `~/ps5work/Transmission-PS5/scripts/deps.sh` (SDK_URL `ps5-payload-dev/sdk`) | v0.50 знает FW до 14.xx; версию держать одну на все проекты |
| Сборка + проверка импортов | `Transmission-PS5/build.sh`, `scripts/build-elf.sh`, `scripts/check-imports.sh`, `allowed-imports.txt` | Обязательно: loader отвергает ELF с лишними импортами |
| Встраивание файлов в ELF (asm incbin) | `Transmission-PS5/src/asm/` | Для статики (gzip) |
| Список процессов (sysctl KERN_PROC) | `Transmission-PS5/src/manager/procinfo.c` | Основа «что запущено» |
| Модель безопасности | `Transmission-PS5/docs/payload-safety-notes.md` | Песочницы нет, uid 0 — читать перед кодом |
| Payload API (порт 8084, `info`/`status`/`update`/`launch`) | `~/ps5work/ps5-payload-manager/PAYLOAD_API.md` (сверено с исходниками: `src/main.c`, порт 8084) | Кнопки в плитках (M5), см. §3(e); пример клиента на C там же |
| Формат каталога (`payloads.json`, `icons.json`) | `Transmission-PS5/payloads.json`, `PS5HomeScreenManager/payloads.json`, `ps5-payload-manager/CUSTOM_REPOSITORIES.md` | Публикуем ps5-dash в каталоге PM; иконки PNG ~128×128, WebP нельзя |
| Веб-сервер v2 + mobile-first UI + ярлык на главном экране | `~/ps5work/leonida-enhanced-edition/src`, README (порт 1986, `/api/shortcut`) | Идея ярлыка/иконки на home screen |
| Ярлык на главном экране (v1) | `leonida-enhanced-edition/src/webui_shortcut.h`: `/user/app/<id>/sce_sys/{param.json (deeplinkUri = URL страницы), icon0.png}` + `sceAppInstUtilAppInstallTitleDir` (резолв через `wu_sym`, fallback `AppInstallAll`), удаление `sceAppInstUtilAppUnInstall`; HSM (порт 9797) — пример работы с БД главного экрана | Обязательно в v1 (M5), временная иконка |
| i18n: `locales/en.strings` + `ru.strings` + Node-чекеры | `Transmission-PS5/locales`, `tools/` | Тот же формат, чекер полноты в CI |
| CI: build/tests/release workflows | `Transmission-PS5/.github/workflows/{build,tests,release}.yml`, `leonida…/payload-manager.yml` | Уже на checkout@v7, cache@v6, upload-artifact@v7, setup-node@v7 |
| Docker-образ SDK | `leonida…/build/Dockerfile`, `ps5-payload-manager/Dockerfile.sdk` | Для воспроизводимой сборки в CI |
| Мок-сервер фронта | `ps5-payload-manager/frontend/mock-server.js`, `serve.py` | Разработка UI без консоли |

### M3a. Конвейер стартовой базы сигнатур (решения 2/6 + уточнение владельца 2026-12-19)
Отдельный этап, независимый от C-кода payload'а: свой `git worktree`, свой PR, запускается агентом/CI на хосте, не на консоли. Инструмент `tools/catalog-scan/` (Node, без зависимостей кроме `gh`).

**Источники — подключаемые** (`tools/catalog-scan/sources/*.mjs`, общий интерфейс `list() → [{titleid, name, kind, category, description, version, source_repo, artifact_url, sha256, icon_url}]`):
- store-каталоги: первый — `darkxex/ps5-homebrew-catalog` (ProsperoStore; 309 записей `apps/<TITLEID>.json`, проверено 2026-12-19) + агрегат `https://prosperostore.net/api/v1/index.json`;
- `payloads.json` Payload Manager (официальный репозиторий/зеркало PM + `Transmission-PS5`, `PS5HomeScreenManager`) — даёт `pm_id` для кнопок;
- локальные `~/ps5work/*`, `~/PS5HomeScreenManager`, `elfs/`, `testelfs/` — дополнительный источник (исходники уже на диске);
- новые сторы добавляются одним адаптером.

**A) Ingest.** Shallow-clone (`--depth 1`) или `gh api` каталога + index.json; нормализация, дедуп по `source_repo`/titleid. Предфильтр по kind/category/description (ключевые слова server/web/ftp/http/remote/manager/klog/port) → «кандидаты с сетевым сервисом»; остальные (без сетевого сервиса) отбрасываются: ps5-dash показывает только сетевые сервисы, отдельного списка «только запуск» нет.

**B) Скриптовый этап без LLM.** Для каждой записи: README, дерево файлов, topics (`gh api`), **исходники — основной путь**: `source_repo` на теге версии (shallow clone/tarball в `$TMPDIR/catalog-scan/<titleid>/`, вне репо, каждая запись в своём новом каталоге); артефакт НЕ качаем и бинарники НЕ сканируем, если исходники доступны. Фолбэк только при отсутствии/закрытости исходников (нет `source_repo`, репо приватный/удалён): скачать артефакт с проверкой sha256, распаковать zip / ELF как есть (ffpfsc/pkg — только `strings`, без исполнения), confidence не выше low/medium. Grep исходников (и при фолбэке `strings`): `bind|listen|htons\(|#define \w*PORT|:\d{4,5}|http://`, «port» в README; `sce_sys/param.json`. Результат — `evidence.jsonl`: `{titleid, version, port, proto?, file:line|binary-offset, snippet, rule, confidence}`. Правила уверенности: совпадение README+исходник = high; одно место = medium; только strings = low. Однозначные записи сразу превращаются в сигнатуры.

**C) LLM-этап только для неоднозначных** (конфликт портов, только low, нет протокола/пути): шарды по 15–20 записей, дешёвые модели параллельно (`sessions_spawn` с collect и `outputSchema`, вход — только evidence-срез и выдержки README, не весь репо), затем один проход сведения/разрешения конфликтов. Выход — записи `signatures.json`: `id, name, ports, kind, probe {path, expect: title/header regex, status}, icon, confidence, evidence[], source, titleid, version, pm_id`.

**D) Кэш и инкрементальность.** Ключ `titleid+version+sha256` (`.cache/catalog-scan/`, в `.gitignore`); повторный запуск обрабатывает только изменённое. GitHub: один токен (`github-pat`/`gh`), ≤1 запрос/с, учёт `X-RateLimit-Remaining`, ретраи с backoff на 403/429/5xx, ETag/`If-None-Match`. Коммитятся только `signatures.json`, `docs/signatures-sources.md` (срез evidence для принятых сигнатур); артефакты и полный JSONL — нет (полный — CI-артефакт).

**E) Ручная валидация.** `docs/signatures-review.md` — список low/medium-confidence (порт, как проверить, ожидаемый ответ) для владельца на PS5 12.60; после проверки — флаг `verified: true`.

Автотесты: схема, уникальность id, нет конфликтов порт+match у high, фикстуры ответов → матчер, юнит-тесты регэкспов на сохранённых README/strings.

Оценка: ~309 записей, ожидаемо 40–70 с сетевым сервисом. A+B: ~1500–2500 вызовов GitHub API (в лимите 5000/ч одного токена), загрузка артефактов ~2–5 ГБ транзитом, ~30–60 мин первый прогон, повторный — минуты. C: ~15–30 неоднозначных записей → 2–3 шарда × ~30–60 тыс. токенов дешёвой модели + сведение ~30 тыс. токенов Sonnet; итого ≲300 тыс. токенов. Разработка инструмента: 1–2 дня агента (S–M).

Уже подтверждено (исходники/README, 2026-12-19):

| Сервис | Порт | Тип | Источник |
|---|---|---|---|
| elfldr | 9021 (9020 — старый/лог) | приём ELF — **только connect, без данных** | README shsrv/ftpsrv/etaHEN, `Transmission-PS5/src/manager/launch.c` |
| Payload Manager | 8084 | HTTP + API | `ps5-payload-manager/src/main.c:135` |
| Transmission (WebUI/RPC) | 9091 (+9092 файловый пикер) | HTTP | `Transmission-PS5/src/common/ps5tm_common.h` |
| Leonida EE | 1986 (lock 47991, не HTTP) | HTTP | `leonida…/src/webui_server.h` |
| HomeScreenManager | 9797 | HTTP | `PS5HomeScreenManager/src/main.c`, README |
| websrv | 8080 | HTTP | README ps5-payload-dev/websrv |
| ftpsrv | 2121 | FTP-баннер | README ps5-payload-dev/ftpsrv |
| klogsrv | 3232 | TCP-поток лога (не HTTP; без отправки данных) | README ps5-payload-dev/klogsrv |
| shsrv | 2323 | telnet | README ps5-payload-dev/shsrv |
| etaHEN | 9081 klog, 1337 FTP (опц.), 9090 PKG installer, 12800 PKG installer V2 WebUI, 8000 Discord RPC (опц.), 9021 elfldr | разное | README etaHEN/etaHEN |

## 3. Обнаружение сервисов

### (a) Скан портов
- Сканирует сам payload, `connect()` на `127.0.0.1` (без сети, без нагрузки на LAN). Неблокирующие сокеты + `poll`, до ~32 одновременно, таймаут 150–300 мс (localhost отвечает RST мгновенно).
- Сканируется только сама консоль. Режимы: «быстрый» (по умолчанию) — порты из `signatures.json` + пользовательские `extra_ports` (<1 с); «полный» — 1–65535 (по ~64 параллельно ≈ 10–60 с) только по отдельной команде, с прогрессом.
- Безопасность: только TCP connect + немедленный close; не слать данные на неизвестные порты в полном режиме, кроме безопасного HTTP-probe (см. b). Не трогать порты отладчика/ядра (исключения в конфиге: 9020/9021 elfldr — connect без отправки данных, иначе можно «загрузить» мусор как ELF!).
- Сокеты, слушающие только на IP консоли (не на 0.0.0.0) — дополнительно пробовать её LAN IP (`getifaddrs`).
- Стартовый список портов — таблица M3a (§2); в «тихие» (connect без данных) по умолчанию: 9020, 9021, 3232, 9081, 9090, 47991. ps5-dash сам — 10000 (исключается из результатов).

### (b) Идентификация
- Probe по открытому порту: `GET / HTTP/1.0` с таймаутом 1 с, читаем ≤16 КБ; извлекаем статус, `Server`, `<title>`, favicon; затем опционально пути из сигнатур (`/api/v1/info`, `/transmission/web/`, `/api/status`).
- Не-HTTP: читаем баннер 300 мс без отправки (FTP «220 …»). Сервисы без HTTP показываем как «сервис без веба» (скрыты по умолчанию).
- База сигнатур — JSON, встроена в ELF + обновляемая пользователем (`signatures.local.json`) и, позже, по URL из GitHub. Совпадение: порт (+), title/regex, header, путь+JSON-ключ; score, побеждает максимальный. Неопознанный HTTP → плитка «Unknown :port» с title.

### (c) Системные механизмы
- Список процессов (`sysctl KERN_PROC`) — работает, уже в Transmission. Даёт имена payload'ов (`ki_comm`), но не порты.
- Сокеты процесса: FreeBSD `KERN_PROC_FILEDESC` / `net.inet.tcp.pcblist` — на PS5 **не проверено**, могут быть урезаны; проверить спайком в M3 (если работает — порт→процесс без скана).
- Payload Manager API: даёт установленные копии и версии по catalog id, но не порты и не общий список «что запущено» (API level 1). Используется для кнопок в плитках, см. (e).
- Файлы: `/data/…` папки payload'ов (`/data/Transmission`, PM-хранилище) — эвристика «установлено», хрупко.
- Вывод: основной механизм — скан+сигнатуры; процессы и PM — обогащение. Kernel-хаки не нужны и не делаем.

### (e) Кнопки Payload Manager в плитках (решение 4)
Сверено с `PAYLOAD_API.md` и `ps5-payload-manager/src/main.c` (порт 8084, API level 1):
- Браузер PM напрямую **не вызывает**: PM отвергает POST с чужим `Origin`/`Referer` (страница на :10000 — другой сайт). Цепочка: UI → `POST /api/v1/pm/{action}?id=` ps5-dash → сервер ps5-dash → `127.0.0.1:8084`.
- `GET /api/v1/info` — при старте и раз в N минут: есть ли PM, `api` ≥1, `enabled` (если `false` — кнопки скрыты, подсказка «включите API в настройках PM»).
- `GET /api/v1/status?id=<pm_id>` — для плиток с `pm_id` (из сигнатуры или ручной привязки): `installed`, `slots[]`, `installed_version`/`latest_version`, `update_available`, `updatable`/`reason`, `stale`. Кэш на сервере; `refresh=1` только по кнопке «Проверить обновления» (PM лимитирует 2 мин).
- `POST /api/v1/update?id=|slot=` с заголовком `X-PLDMGR-Request: 1`, без тела — кнопка «Обновить» (если `update_available && updatable`). Долго (десятки секунд) → отдельный рабочий поток, таймаут ≥120 с, прогресс в UI через SSE.
- `POST /api/v1/launch?id=|slot=` (тот же заголовок) — кнопка «Запустить» только у offline-плиток; при online скрыта/с подтверждением (PM запускает вторую копию, никогда не останавливает). При нескольких копиях (`ambiguous_slot`) — выбор slot в UI.
- Ошибки `ok:false` (`api_disabled`, `ambiguous_slot`, `local_slot`, `source_removed`…) показываются в тосте по ключу i18n.
- Зависимость: формат `PAYLOAD_API.md` v1; при `api` > известного — работаем по v1, при отсутствии PM — кнопок нет, всё остальное работает. Автотесты: мок PM (Node) с ответами из документа, включая ошибки и медленный update.

### (d) Ручной режим
Добавить/править/удалить плитку: имя, URL (host/port/path, можно внешний), иконка, группа, проверка статуса (http/tcp/none). Найденные сканом плитки можно «закрепить», переименовать, скрыть.

Приоритет: ручные плитки + статус (M2) → база сигнатур (M3a) → быстрый скан (M3) → кнопки PM, ярлык, процессы, полный скан (M5).

## 4. Архитектура

- Payload на C (SDK, clang, как Transmission/Leonida). Альтернативы (Python/Node на консоли) не годятся. Один ELF, без доп. процессов; single-instance по lock-порту.
- HTTP-сервер: свой минимальный на `poll` (или взять из Leonida web server v2 — оценить код в M1); keep-alive не обязателен; лимиты на размер запроса.
- Порт: **10000** по умолчанию (не занят ни одним известным payload'ом из таблицы M3a), настраивается; при занятости — уведомление и следующий свободный 10001…10009.
- REST API (`/api/v1`):
  - `GET info` — версия, FW, IP, uptime.
  - `GET tiles`, `PUT tiles` (весь список, с ревизией), `POST tiles`, `PATCH/DELETE tiles/{id}`.
  - `GET status` — статусы всех плиток (кэш сервера); `GET events` — SSE с изменениями.
  - `POST scan?mode=quick|full`, `GET scan` — прогресс/результаты; `POST scan/accept`.
  - `GET/PUT settings`; `GET signatures`; `GET/POST backup` (экспорт/импорт JSON).
  - `GET icon/{name}` — встроенные иконки; `POST icons` — загрузка своей (≤256 КБ PNG/SVG).
  - `POST background` — загрузка фона (JPEG/PNG ≤4 МБ, сервер хранит `/data/ps5-dash/bg/`); `GET bg/{name}` — встроенные фоны.
  - `GET/POST pm/{info|status|update|launch}` — прокси-вызовы PM (§3e).
  - `GET/POST shortcut` (`install|remove`) — ярлык на главном экране.
- Хранение: `/data/ps5-dash/config.json` (+ `config.json.bak`, атомарная запись tmp+rename, `schema_version` и миграции), `icons/`, `signatures.local.json`, `log.txt` с ротацией.
- Health-check делает **сервер** (TCP/HTTP к 127.0.0.1, интервал из настроек, по умолчанию 15 с; параллельно, таймаут 1 с). Браузер не может: CORS/no-cors даёт только opaque-ответы, разные порты = разные origin. Внешние URL (не консоль) — сервер тоже проверяет.
- Доставка статусов: SSE с fallback на polling `GET status` (наличие `EventSource` на 12.60 — пункт feature-теста M1).
- Ярлык на главном экране (v1): как Leonida — `/user/app/PSDH10000/sce_sys/param.json` с `deeplinkUri` = `http://127.0.0.1:10000/`, `icon0.png` 512×512 (временная иконка, позже заменить), регистрация `sceAppInstUtilAppInstallTitleDir` (резолв `dlsym` в рантайме, чтобы не добавлять NEEDED-импорт — урок бисекции Leonida 1.3.0), удаление `sceAppInstUtilAppUnInstall`. ID тайтла уточнить, чтобы не пересечься с HSM (PPSA97979). Кнопки «Создать/удалить ярлык» в настройках; авто-создание при первом запуске — опция.
- Статика: собранные `index.html/app.js/app.css` (gzip) встраиваются в ELF через incbin; `Content-Encoding: gzip`, ETag. Dev-режим: отдавать из `/data/ps5-dash/www`, если папка есть.

## 5. Фронтенд

- Vanilla JS (ES2017, без транспайлера в runtime) + CSS; сборка esbuild (target `safari12`) → один бандл; без фреймворков, бюджет ≤60 КБ gz.
- Совместимость WebKit PS5 на 12.60 (поиск в сети на момент v2 недоступен, данные не подтверждены; ориентир — ~Safari 12–13 по UA, джейлбрейк-цепочки этой линии FW идут не через браузер, браузер штатный и обновлён Sony; точную картину даст feature-тест M1, который владелец прогонит на 12.60): grid и flex — да, CSS variables — да, `gap` у flex — нет (использовать margin), `aspect-ratio`/`:has`/container queries — нет, `?.`/`??` — нет (транспилировать), `fetch`/Promise — да. Тест-страница фич в M1 на реальной консоли.
- D-pad: браузер PS5 двигает курсор-указатель; делаем свою spatial-навигацию (стрелки/Enter/Escape → геометрический поиск ближайшего фокусируемого элемента), крупный видимый фокус, Gamepad API — опционально, проверить.
- Адаптивность: сетка `repeat(auto-fill, minmax(var(--tile), 1fr))`; ТВ: крупный шрифт, overscan-отступы 5%, `rem` от ширины; телефон: 2 колонки, нижние кнопки; 4K = масштаб через `devicePixelRatio`.
- Дизайн: минимализм, карточки с иконкой, именем, хостом:портом, точкой статуса (зелёный/серый/жёлтый «проверяется»); тёмная/светлая/авто, акцент (палитра + свой hex), фон (цвет; встроенные картинки и паттерны; загрузка своей картинки с выбором cover/contain/tile и затемнения для читаемости), размеры S/M/L, группы со сворачиванием, drag-and-drop на телефоне и режим «переместить» кнопками на PS5.
- Иконки: встроенный набор SVG (монохромный, под акцент) + иконки известных payload'ов из сигнатур + загрузка своих.
- Встроенные фоны: 6–8 фото (сжатые JPEG ~1920×1080, ≤250 КБ каждое, в ELF или отдельной папкой, если ELF > 1 МБ) из **Unsplash/Pexels** (лицензии разрешают бесплатное использование и распространение в составе ПО без атрибуции; автора всё равно указываем в `docs/CREDITS.md`) либо CC0 с Wikimedia Commons; + 6–10 SVG-паттернов (CC0/MIT: Hero Patterns — CC BY 4.0, требует атрибуции; предпочтительно сгенерировать свои SVG-паттерны, тогда они под GPL проекта). Перед добавлением каждого файла — запись источника и лицензии в CREDITS.md, CI-проверка, что у каждого ассета есть запись.
- i18n: механизм ключей с плюрализацией; `locales/en.json`, `ru.json` (CI-проверка полноты и неиспользуемых ключей; en — запасной), выбор языка в настройках, автоопределение по `navigator.language`. Новый язык = один файл.

## 6. Модель данных (черновик)

```json
// config.json
{ "schema_version": 1, "rev": 12,
  "settings": { "theme": "dark|light|auto", "accent": "#4f8cff", "tile_size": "m", "lang": "ru",
    "background": {"type": "color|builtin|pattern|image", "value": "#101418", "fit": "cover", "dim": 0.4},
    "status_interval_s": 15, "show_offline": true, "show_unknown": false, "port": 10000, "shortcut": {"installed": false},
    "scan": {"auto_quick_on_start": true, "extra_ports": [], "exclude_ports": [9020, 9021]} },
  "groups": [ {"id": "g1", "name": "Media", "order": 0, "collapsed": false} ],
  "tiles": [ {"id": "t1", "name": "Transmission", "url": "http://{host}:9091/transmission/web/",
    "icon": "builtin:transmission", "group": "g1", "order": 0, "hidden": false,
    "source": "manual|scan|pm", "signature": "transmission", "pm_id": "transmission-ps5",
    "check": {"type": "http|tcp|none", "port": 9091, "path": "/", "expect": [200, 401]} } ] }
```
`{host}` подставляется браузером (IP, по которому открыта страница) — ссылки работают и на PS5, и с телефона.

```json
// signatures.json
{ "version": 1, "signatures": [ { "id": "transmission", "name": "Transmission", "icon": "transmission",
   "ports": [9091], "kind": "http", "path": "/transmission/web/",
   "match": [ {"probe": "/transmission/rpc", "status": 409, "header": "X-Transmission-Session-Id"} ],
   "pm_id": "transmission-ps5", "process": "transmission_d", "quiet": false,
   "source": "Transmission-PS5/src/common/ps5tm_common.h" } ] }
```
Статус (runtime, не хранится): `{ "id": "t1", "state": "online|offline|unknown", "latency_ms": 3, "checked_at": 1766180000 }`.

## 7. Этапы

Тесты на консоли делает **владелец** (агенты консоль не трогают). Для каждого этапа агенты сами прогоняют автотесты и моки в CI и локально; в PR — чек-лист ручной проверки, который владелец отмечает на PS5 FW 12.60. Этап закрыт, когда зелёный CI + отмеченный чек-лист.

| M | Объём | Автотесты/моки (агенты) | Размер |
|---|---|---|---|
| M0 каркас | структура, deps.sh (SDK v0.50), build.sh, check-imports, hello-ELF, CI build+tests+release, LICENSE GPL-3.0-or-later, README | CI-сборка, check-imports против allowed-imports.txt, артефакт ELF | S |
| M1 сервер+статика | HTTP-сервер, incbin, `/api/v1/info`, lock-порт, порт 10000 + fallback, лог, страница feature-теста браузера | хостовая сборка сервера (POSIX), curl-тесты, 50 параллельных запросов, фаззинг парсера запросов, лимиты размера | M |
| M2 плитки+статус | config.json (атомарно, миграции), CRUD API, health-checker, SSE/polling, UI сетки, D-pad, ru+en | unit C (config, миграции, health), мок-сервер Node для фронта, page-тесты (jsdom/Playwright на хосте), i18n-чекер | L |
| M3a конвейер сигнатур | §2 M3a: `tools/catalog-scan/` (источники-адаптеры, A–E), `signatures.json`, `signatures-sources.md`, `signatures-review.md` | схема, фикстуры → матчер, юнит-тесты правил, мок-источник для CI без сети, проверка кэша | S–M |
| M3 скан+идентификация | быстрый/полный скан, probe, «тихие» порты, UI «найдено», спайк pcblist/filedesc | хостовые фейковые сервисы на localhost (HTTP/FTP/telnet/«elfldr», который падает тест, если получил данные), тест таймаутов | M–L |
| M4 кастомизация | темы/акцент/фон (встроенные+паттерны+загрузка)/размеры/группы/порядок/иконки/язык/интервал, экспорт/импорт | page-тесты настроек, тест загрузки файлов (размер/тип), CREDITS-чекер ассетов, визуальные снимки 1080p/телефон на хосте | M |
| M5 интеграции/релиз | кнопки PM (§3e), ярлык на главном экране, процессы, запись в payloads.json/icons.json, docs, CHANGELOG | мок PM API (все ответы/ошибки/медленный update), unit сборки param.json, проверка импортов (shortcut-функции только через dlsym) | M |

Чек-листы ручной проверки владельцем (PS5, FW 12.60):
- **M0:** ELF загружается через elfldr 9021 и через PM; появляется уведомление/строка в `/data/ps5-dash/log.txt`; повторная загрузка — сообщение «уже запущен».
- **M1:** `http://127.0.0.1:10000` открывается в браузере PS5 и `http://<IP>:10000` с телефона; feature-отчёт отправлен в `docs/browser-12.60.json` (кнопкой «Отправить» на странице); при занятом 10000 — переход на 10001 с уведомлением.
- **M2:** добавить/изменить/удалить плитку с PS5 (D-pad) и с телефона; после перезапуска консоли плитки на месте; остановить/запустить Transmission — точка меняется ≤ интервал+1 с; переключение ru/en.
- **M3a:** пройти `docs/signatures-review.md` на PS5 12.60 (запустить payload, открыть порт/путь, отметить); проверить, что используемые payload'ы есть в `signatures.json`.
- **M3:** запустить 4–5 payload'ов (PM, Transmission, HSM, websrv, ftpsrv/etaHEN) → быстрый скан находит и правильно называет; полный скан не роняет консоль и сервисы; elfldr после скана работает (загрузка ELF проходит).
- **M4:** каждая настройка применяется без перезагрузки; встроенный фон, паттерн и свой загруженный фон на ТВ 1080p/4K и телефоне; экспорт → сброс → импорт возвращает всё.
- **M5:** у плитки с PM: версия видна, «Обновить» обновляет, «Запустить» запускает offline-payload; при выключенном API PM — понятная подсказка; ярлык создаётся, появляется на главном экране, открывает дашборд, удаляется кнопкой; установка ps5-dash «с нуля» из каталога PM.

Параллельно (отдельные `git worktree`, каждый — свой PR на main): после M0 — фронтенд на мок-сервере ‖ C-сервер (M1) ‖ M3a (только хост); в M3 UI «найдено» ‖ сканер на C; M4 почти целиком фронт ‖ M5 интеграции на C.

## 8. Риски и открытые вопросы

Риски: урезанный WebKit (решается feature-тестом в M1); probe в «чувствительные» порты (elfldr, отладчики) — только исключения и connect без данных; нагрузка полного скана; конфликт порта; размер ELF (статика gzip, ≤1 МБ); различия FW.

Решено (владелец, 2026-12-19, `docs/DECISIONS.md`):
1. Порт по умолчанию — 10000.
2. Скан по списку известных портов; список строит конвейер M3a по store-каталогам (ProsperoStore и др.), payloads.json PM и локальным проектам, дальше пополняется вручную; полный скан 1–65535 только по отдельной команде.
3. Сканируем только саму консоль.
4. Payload Manager — плитки с кнопками (запустить/обновить) через PM API (§3e).
5. Ярлык/иконка на главном экране — в v1, временная иконка.
6. Обязательные сервисы — по результатам M3a.
7. PIN не нужен.
8. Лицензия GPL-3.0-or-later.
9. Консоль тестирует владелец; целевая FW 12.60.
10. i18n-механизм, языки ru + en.
11. Фон — загрузка своей картинки + встроенные картинки/паттерны.

Новые вопросы:
0. Кроме ProsperoStore — какие ещё сторы/каталоги подключить в M3a?
1. ID тайтла для ярлыка (предлагаю `PSDH10000`-подобный, не пересекающийся с HSM/Leonida) — устраивает, или есть своя схема ID?
2. Встроенные фото-фоны: Unsplash/Pexels (без атрибуции, но не CC0) допустимы, или только CC0/свои?
3. Кнопка «Запустить» у уже online-плитки: скрывать совсем или показывать с подтверждением (PM запустит вторую копию)?
4. Создавать ярлык автоматически при первом запуске или только по кнопке?

## 9. Принципы репо

- PR на `main`, один PR на логическую группу, не стекать.
- Conventional Commits; `VERSION` вручную не правим — релизный workflow считает версию из коммитов (`feat:` minor, `fix:` patch, `feat!:` major).
- Коммиты от `xyzroe <i@xyzroe.cc>`; squash-merge `gh pr merge --squash --author-email i@xyzroe.cc`.
- Workflows только на актуальных major actions (не Node 20): checkout@v7, cache@v6, upload-artifact@v7, setup-node@v7 — перед правкой сверять через `gh api repos/actions/<name>/releases/latest`.
- Лицензия: GPL-3.0-or-later (решено; переиспользование кода Transmission-PS5).
- Каждая фича — с тестами (unit для парсеров/сигнатур на хосте, page-тесты фронта на мок-сервере); на консоли проверяет владелец по чек-листу этапа (§7); в PR честно писать, что проверено автотестами, а что ждёт ручной проверки.
