# ps5-dash — план работы

Статус: v3 (2026-12-19) — слияние двух независимых планов: `docs/archive/PLAN-opus-v2.md` (Opus) и
`docs/archive/PLAN-glm54.md` (GLM 5.4). Приоритет: `docs/DECISIONS.md` > этот план > архив.
Целевая прошивка **12.60**, порт **10000**, лицензия **GPL-3.0-or-later**, языки ru + en. Кода пока нет.

## 1. Резюме, цели, не-цели

Один ELF для PS5 с jailbreak: встроенный HTTP-сервер на :10000 отдаёт дашборд — сетку плиток **сетевых
сервисов** консоли (веб-UI и TCP-сервисы других payload'ов) со ссылкой, иконкой и индикатором online/offline.
ps5-dash **не Payload Manager**: приложения без сетевого сервиса не показываем и списков «только запуск» не ведём.

Принцип: **толстый сервер, тонкий клиент.** Скан, пробы, health-check и вызовы Payload Manager делает сервер
на C; браузер ходит только на свой origin и получает готовое состояние (`actions` плитки считает сервер).

Цели v1 (0.1.0):
1. Открыть `http://<ip>:10000` или ярлык на главном экране — сразу видно, что работает.
2. Автообнаружение: процессы + скан известных портов + проба по сигнатурам; ручные плитки.
3. Кнопки «Запустить» (только offline и установлен в PM) и «Обновить» через API Payload Manager.
4. Браузер PS5 (D-pad, 1080p/4K), телефон, ПК; ru + en с механизмом для новых языков.
5. Кастомизация: тема, акцент, фон (встроенные картинки/паттерны + своя), размер, группы, порядок, иконки.
6. База сигнатур из сторов — воспроизводимый конвейер с evidence на каждую запись.

Не-цели v1: остановка процессов; запуск ELF в обход PM (через elfldr :9021); прокси к сервисам; PIN/HTTPS;
LAN-устройства/mDNS; собственный установщик из сторов; регулярный полный скан 1–65535 (только по команде);
kernel-хаки.

## 2. Что переиспользуем (проверено по исходникам 2026-12-19)

| Что | Откуда | Как |
|---|---|---|
| Docker-сборка | `~/ps5work/leonida-enhanced-edition/build/{Dockerfile,build.sh}` | Основа; SDK поднять до **v0.50** (в Leonida v0.42), пин версии + sha256; перед сборкой `gh api repos/ps5-payload-dev/sdk/releases/latest` |
| Проверка импортов | `Transmission-PS5/scripts/check-imports.sh`, `allowed-imports.txt` | Обязательно: лишний NEEDED = отказ loader'а/зависание |
| incbin статики | `Transmission-PS5/src/asm/` | gzip-ассеты в ELF |
| HTTP-сервер | `leonida…/src/webui_server.h` (скелет), SSE — `ps5-payload-manager/src/http_server.c` | Свой мини-сервер на `poll`/потоках, SSE по образцу PM |
| Процессы | `Transmission-PS5/src/manager/procinfo.c`, `ps5-payload-manager/src/process_mgr.c` (`sysctl KERN_PROC`) | Уровень A обнаружения; на консоли работает |
| `KERN_PROC_FILEDESC` | `procinfo.c:272`, `PS5HomeScreenManager/src/platform_ps5.c:242` | На PS5 работает (для файлов); сокеты (`kf_sock_*`, порт) — **не проверено** → спайк S2 |
| Payload API | `ps5-payload-manager/PAYLOAD_API.md`, `src/http_server.c` | info/status/update/launch на 8084 (§3.5) |
| Ярлык | `leonida…/src/webui_shortcut.h` (в процессе, `kernel_dynlib_resolve` по NID `Wudg3Xe3heE`), `Transmission-PS5/src/icon-helper/` (отдельный helper, libSceIpmi→libSceAppInstUtil) | §4.5 |
| Факты WebKit/ввода | `Transmission-PS5/CLAUDE.md` §5, §8 | D-pad=Arrow*, Square=F2; свои диалоги вместо alert/select |
| Полифиллы, цель сборки | `ps5-payload-manager/frontend/{src/polyfills.js,vite.config.js}` | target safari11 — подтверждённо работает на консоли |
| Мок-сервер UI | `ps5-payload-manager/frontend/mock-server.js` | Фронт без консоли |
| Хост-тесты | `Transmission-PS5/src/icon-helper` (`PS5TM_HOST_TEST`) | POSIX-ядро собирается на хосте |
| i18n-чекер | `Transmission-PS5/locales`, `tools/` | Полнота/неиспользуемые ключи |
| Формат каталога | `payloads.json`/`icons.json` (Transmission, HSM, PM `CUSTOM_REPOSITORIES.md`) | Источник `pm_id`; публикация ps5-dash; PNG ~128², без WebP |

Лицензии: Transmission-PS5, HSM, Payload Manager — GPL-3.0; при копировании кода сверять LICENSE и ставить шапку
происхождения; `THIRD_PARTY_NOTICES.md`, ассеты — `CREDITS.md`.

## 3. Обнаружение сервисов

Три слоя сводятся сервером в один реестр. Приоритет полей: **ручное > обнаруженное > сигнатура**.
- `signatures.json` (в ELF) + `signatures.local.json` (пользователь) — что за сервис и как узнать.
- discovered (память + `/data/ps5-dash/state.json`) — что найдено сейчас.
- `config.json` — правки пользователя, порядок, скрытые, ручные плитки.
Автоплитка появляется при совпадении сигнатуры; «закреплённая» остаётся и offline; незакреплённая пропавшая
через 24 ч уходит в свёрнутую группу «Неактивные».

### 3.1 Уровень A — процессы (дёшево, каждые ~5 с)
`sysctl KERN_PROC` → `ki_comm`/путь; `match.process` в сигнатуре (regex). Совпадение = «процесс есть», порт из
сигнатуры, ждём подтверждения уровнем C. Часто имя `payload.elf` → молчит, работают B/C. Только обогащение.

### 3.2 Уровень A' — порт по процессу — **ОТКЛОНЁН по факту (S2 FAIL на 12.60)**
Проверено на консоли (`docs/probe-12.60.json`): `KERN_PROC_FILEDESC` вернул ошибку для 99 из 101 процесса, сокетов
нет (S2a FAIL); `net.inet.tcp.pcblist` — errno 2 (S2b FAIL). Опция `discovery-filedesc` удалена из основного кода
(fix-shortcut-lock); спайк остался только в probe как зафиксированный отрицательный результат. Порты — только B.
S1 (список процессов) работает: имена `Transmission.elf`, `transmission_d.elf`, `leonida-webui`, `HomeScreenManager`,
`pldmgr.elf`, `web-file-mgr.elf`, `elfldr.elf` добавлены в `match.process` сигнатур (+1 к счёту, не отдельный признак).

### 3.3 Уровень B — скан известных портов
- Только саму консоль, по **адресу её сетевого интерфейса** (`src/core/netif.c`, getifaddrs; требование владельца 2026-12-20:
  сервис может слушать только на интерфейсе, а не на 0.0.0.0, loopback даёт ложные offline). 127.0.0.1 — лишь аварийный
  фолбэк без сети (UI: «нет сети»). Другие LAN-устройства не сканируем.
- Список = `ports[]` всех сигнатур + порты ручных плиток + `extra_ports`; без 10000 (мы).
- Неблокирующий `connect()`+`poll`, параллелизм 16–32, таймаут 250 мс, connect → сразу close.
- Быстрый: при старте, каждые 60 с, по кнопке (<1–3 с). Полный 1–65535: только командой, с прогрессом и
  подтверждением, 64 параллельно (~10–60 с), без отправки данных на неизвестные порты кроме HTTP-пробы.
- **Тихие порты** (connect без данных, никогда не пробуем): 9020/9021 elfldr (иначе «загрузим» мусор как ELF),
  3232 klog, 9081, 9090, 47991 и всё, что сигнатура помечает `quiet: true`.

### 3.4 Уровень C — проба (опознание + health)
- HTTP: `GET <probe.path> HTTP/1.0`, таймаут 1–2 с, читаем ≤32 КБ: статус, `Server`, `WWW-Authenticate`,
  `<title>`, подстрока/regex тела, при необходимости второй путь/JSON-ключ.
- Не-HTTP: баннер 300 мс без отправки (FTP «220», telnet). Такие плитки видны (это сетевой сервис), ссылка — `ftp://`
  или подсказка «открывается клиентом».
- (RECOG4, 2026-12-22: порт сам по себе не опознаёт — нужен title/заголовок/баннер/процесс, только порт = «возможно»; точные правила в `docs/API.md`, Discovery.) Конфликт — побеждает больше совпавших; иначе «Неизвестный сервис
  :порт» (по умолчанию скрыт настройкой `show_unknown`) с кнопкой «Это …».
- Health делает **сервер** (браузер не может: разные порты = разные origin, no-cors непрозрачен): 5 с для
  видимых/закреплённых, 30 с для остальных; гистерезис offline после 2 неудач, online после 1 успеха;
  `rttMs` — медиана 5 замеров; версия — `match.version` regex или из PM.

### 3.5 Payload Manager (кнопки, решение 4)
Проверено по `ps5-payload-manager/src/http_server.c:100-110,520`: мутации отклоняются при `Sec-Fetch-Site:
cross-site`, при чужом `Origin`/`Referer`; без них нужен `X-PLDMGR-Request: 1`. Значит из браузера страницы :10000
PM **недоступен**; наш сервер шлёт запрос без Origin + маркер → проходит. Цепочка: UI → `POST /api/v1/tiles/{id}/
{launch|update}` → ps5-dash → `<IP интерфейса>:8084`.
- `GET /api/v1/info` при старте и раз в 10 мин: есть ли PM, `api ≥ 1`, `enabled` (выключен → кнопки скрыты,
  подсказка «включите API в PM»).
- `GET /api/v1/status?id=<pm_id>` по всем `pm_id` из сигнатур/ручных привязок, без `refresh` (кэш); `refresh=1`
  только по кнопке «Проверить обновления» (лимит PM 2 мин).
- `POST update` — «Обновить» при `update_available && updatable`; отдельный поток, таймаут ≥120 с, прогресс по SSE.
- `POST launch` — «Запустить» **только** при offline + installed; у online скрыта (решение). `ambiguous_slot` →
  выбор slot. Ошибки `ok:false` → тост по i18n-ключу кода.
- Неофициальные эндпоинты PM (`/processes_list`…) не используем. Чужие каталоги (`/data/pldmgr/`) не читаем.
- Нет PM / API выключен → всё, кроме кнопок, работает. Перечислить «все установленные» PM не умеет — только по id.

### 3.6 Ручной режим
Добавить/изменить: имя, URL или порт, иконка (встроенная/загрузка PNG/SVG ≤256 КБ), проба (авто/нет/своя),
группа, `pm_id`. Для сигнатурных — только `override` с «Сбросить». Скрыть/вернуть, закрепить, экспорт/импорт.

### 3.7 Конвейер сигнатур из сторов (M3a, хост/CI, не консоль)
`tools/catalog-scan/` (Node, без зависимостей кроме `gh`), отдельный worktree. Детали — `docs/DECISIONS.md`.
- **Источники-адаптеры** `sources/*.mjs`, интерфейс `list() → [{titleid,name,kind,category,description,version,
  source_repo,artifact_url,sha256,icon_url}]`: ProsperoStore (`darkxex/ps5-homebrew-catalog`, ~309 `apps/<TITLEID>.json`
  + `prosperostore.net/api/v1/index.json`), `payloads.json` PM (даёт `pm_id`), прочие сторы, найденные агентом;
  локальные `~/ps5work/*` — дополнение.
- **A Ingest**: нормализация, дедуп по `source_repo`/titleid, предфильтр «есть сетевой сервис»; прочее отбрасываем.
- **B без LLM, исходники в приоритете**: README, дерево, topics; клон на теге версии в `$TMPDIR/catalog-scan/<titleid>/`
  (новый пустой каталог на запись, без исполнения). Артефакт (sha256, `strings`) — только если исходников нет,
  confidence ≤ medium. Правила: `bind|listen|htons\(|#define \w*PORT|:\d{4,5}|http://`, «port» в README.
  → `evidence.jsonl` `{titleid,version,port,proto,file:line,snippet,rule,confidence}`; README+код = high.
- **C LLM только для неоднозначных**: шарды по 15–20, дешёвые модели параллельно (collect + `outputSchema`, на вход
  только срез evidence), один проход сведения.
- **D** кэш `titleid+version+sha256` в `.cache/` (gitignore); один токен `github-pat`/`gh`, ≤1 req/s, backoff 403/429/5xx, ETag.
- **E** `docs/signatures-review.md` — low/medium владельцу на 12.60 → `verified: true`.
- Выход (коммитится): `signatures.src.json` (с evidence) → сборка в компактный `signatures.json` для ELF
  (без evidence; с RECOG4 `low` тоже входит) + `docs/signatures-sources.md`. Стартовые 15–20 сигнатур (таблица ниже) вносятся
  вручную в M2, чтобы не ждать конвейер. Хост-тест: каждая сигнатура против сохранённого мок-ответа.
- Оценка: 40–70 сетевых из ~309; A+B ~1.5–2.5 тыс. запросов GitHub, 30–60 мин первый прогон; C ≲300 тыс. токенов.

Уже подтверждено по исходникам/README:

| Сервис | Порт | Тип | Источник |
|---|---|---|---|
| elfldr | 9021 (9020 стар.) | **тихий**, без данных | README shsrv/ftpsrv/etaHEN, `Transmission-PS5/src/manager/launch.c` |
| Payload Manager | 8084 | HTTP + API | `ps5-payload-manager/src/main.c:135` |
| Transmission | 9091 (+9092) | HTTP | `Transmission-PS5/src/common/ps5tm_common.h` |
| Leonida EE | 1986 (lock 47991 тихий) | HTTP | `leonida…/src/webui_server.h` |
| HomeScreenManager | 9797 | HTTP | `PS5HomeScreenManager/src/main.c` |
| websrv / ftpsrv / shsrv | 8080 / 2121 / 2323 | HTTP / FTP / telnet | README ps5-payload-dev |
| klogsrv | 3232 | тихий поток | README ps5-payload-dev/klogsrv |
| etaHEN | 9081 klog, 1337 FTP, 9090, 12800 WebUI, 8000 | разное | README etaHEN |

## 4. Архитектура

### 4.1 Состав
Один ELF `ps5-dash.elf`, C11, SDK v0.50, без внешних библиотек. POSIX-ядро `src/core/` собирается и на хосте
(тесты), платформенное — за `platform.h` (PS5/HOST). Single-instance: каждая копия ставит имя процесса
`ps5-dash.elf`/`ps5-dash-probe.elf` (`SYS_thr_set_name`, как Transmission/Leonida/PM; иначе elfldr даёт `payload.elf`);
новая копия находит прежние по точному имени (sysctl KERN_PROC, S1) → SIGCONT+SIGTERM (мягкий выход) → SIGKILL через 3 с,
плюс `POST /api/v1/shutdown`, если порт отвечает как ps5-dash; ждёт порт до 8 с и занимает ТОТ ЖЕ порт. Fallback
10001–10009 — только если порт держит чужой сервис; когда он освободится, копия сама возвращается и переписывает ярлык.
(12.60: старые копии без имени висели в состоянии STOP, не отвечали на HTTP → статус -2 → копии копились на 10001+.)

```
src/main.c          старт: lock, конфиг, потоки, ярлык (асинхронно)
src/core/http.c     мини-сервер: listen, до 8 воркеров, лимиты запроса, gzip-статика, ETag
src/core/api.c      REST, CSRF-проверка мутаций   src/core/sse.c   /events
src/core/config.c   config.json: миграции, tmp+rename+fsync, .bak
src/core/registry.c сведение слоёв → плитки + actions
src/core/{proclist,scan,probe,health,pldmgr,json,log}.c
src/ps5/shortcut.c  ярлык (§4.5)   src/ps5/sysinfo.c  FW, IP, язык консоли (dlsym, опц.)
web/                фронт (§5) → web/dist → incbin
```

### 4.2 Потоки
http (воркеры) · scanner (A каждые 5 с, B каждые 60 с) · health (5/30 с) · pldmgr (старт + 10 мин, update в
отдельной задаче) · shortcut (один раз при старте) · monitor (10 с: зависшие задачи, ротация лога, после rest mode —
рескан и переподключение). Ни одна блокирующая операция без таймаута; http не ждёт сеть.

### 4.3 REST API `/api/v1` (контракт — `docs/API.md`, меняется только в main)
| Метод/путь | Назначение |
|---|---|
| `GET state` | всё одним документом: плитки (state, rtt, version, actions), scan, pldmgr, settings; ETag |
| `GET events` | SSE: `state` (патч по плиткам), `scan`, `toast` (код, текст в клиенте); fallback polling `state` 5 с |
| `GET info` | версия, FW, IP, uptime, порт |
| `POST scan` `{mode: quick|full}` | 202 + прогресс в SSE |
| `GET/PUT settings` · `GET/PUT config` (с `rev`) | настройки/весь конфиг, валидация на сервере |
| `POST tiles` · `PATCH/DELETE tiles/{id}` | ручные плитки и override |
| `POST tiles/{id}/{launch|update}` · `POST pm/refresh` | через PM; 503 + код, если недоступен |
| `POST icons` · `POST background` · `DELETE backgrounds/{name}` | загрузки (PNG/SVG ≤256 КБ; JPEG/PNG ≤4 МБ) |
| `GET export` · `POST import` | бэкап config.json |
| `GET/POST shortcut` | состояние / переустановить / удалить |
| `GET diag` | отчёт одним файлом (версия, потоки, скан, хвост лога) |
| `GET /`, `/assets/*`, `/bg/*`, `/icon/*` | статика из ELF; dev: из `/data/ps5-dash/www`, если есть |

Мутации: Origin/Referer = Host, иначе `X-PS5Dash-Request: 1` (CSRF-защита как у PM, не аутентификация; PIN не
нужен). Доступ из LAN разрешён — телефон должен работать.

### 4.4 Файлы на консоли
`/data/ps5-dash/{config.json,config.json.bak,state.json,signatures.local.json}`, `icons/`, `backgrounds/`,
`log/ps5-dash.log` (кольцо 1 МБ × 3). Порт 10000, при занятости — первый свободный 10001–10009 + уведомление и
показ в UI (ярлык переписывается на фактический порт).

### 4.5 Ярлык на главном экране (v1, создаётся при каждом запуске — решение)
`/user/app/<TITLEID>/sce_sys/{param.json,icon0.png}` (512×512, временная иконка), `deeplinkUri =
http://<IP интерфейса>:<port>/` (требование владельца 2026-12-20; переписывается при смене IP/порта; оба рабочих проекта используют 127.0.0.1 — мы нет) (`leonida…/webui_shortcut.h:34`, `Transmission-PS5/src/manager/icon.cc:59`,
`applicationCategoryType 65536`). Регистрация `sceAppInstUtilAppInstallTitleDir` (NID `Wudg3Xe3heE`); **на 12.60 этого NID в
libSceAppInstUtil нет** (S6: `resolve_title_dir`) → как Payload Manager (`app_installer.c:74-90`), Leonida и helper
Transmission: `sceAppInstUtilAppInstallAll` (по имени через dlsym в рантайме), удаление `sceAppInstUtilAppUnInstall`. Идемпотентность: param.json совпадает и marker есть → ничего не делаем.
- Основной путь — **в процессе, как Leonida**: резолв через `kernel_dynlib_resolve` в рантайме, без NEEDED-импорта
  (урок бисекции Leonida 1.3.0), в отдельном потоке с таймаутом, чтобы зависание не трогало HTTP.
- Запасной — **helper-процесс как Transmission** (libSceIpmi раньше libSceAppInstUtil, иначе зависание системы),
  если спайк S6 покажет зависания. **Решение по S6 (2026-12-20): в процессе** — загрузка библиотек и init прошли без
  зависаний (rc 0), сбой был только в отсутствии NID; таймаут потока поднят до 45 с (AppInstallAll регистрирует все папки).
- TITLEID: формат 4 буквы + 5 цифр; кандидат `DASH10000` (напоминает порт), перед фиксацией проверить на коллизии
  по всем подключённым сторам и с HSM `PPSA97979`/Leonida/Transmission — делает конвейер M3a.

### 4.6 Статика
`web/dist` (index.html + app.js + app.css) gzip → incbin; HTML `no-cache`, ассеты с хэшем — долгий кэш.
Бюджет: код ≤60 КБ gz; ELF ≤ ~0,6 МБ (после удаления встроенных фото — ~0,48 МБ: только SVG-узоры ≤8 КБ каждый); свои картинки — файлами в `/data/ps5-dash/backgrounds` (загрузка или выбор на дисках консоли).
при первом запуске. `dist/` не коммитится, собирается в Docker.

## 5. Фронтенд

### 5.1 Стек: TypeScript + esbuild, без фреймворка
- **TypeScript, собирается esbuild** (`--target=safari11`, `--bundle --minify`), один бандл; `tsc --noEmit` только
  для проверки типов в тестах. Не Vite и не Preact: UI = сетка + диалог + страница настроек; фреймворк — лишние
  ~10 КБ и ещё один слой, который надо проверять на WebKit консоли; esbuild — один бинарь, сборка за мс в Docker.
  Типы дают контракт с `docs/API.md` (общий `api-types.ts` с мок-сервером).
- Рендер: маленький `h()`/шаблоны + точечные обновления плиток по SSE-патчам (по id), без virtual DOM.
- Полифиллы — только нужные (по образцу `polyfills.js` PM), проверка по метаданным esbuild.
- CSS свой: переменные, grid/flex, отступы margin (без flex-`gap`), без `:is/:has`, container queries,
  `aspect-ratio`, `backdrop-filter`; итоговый список — в `docs/WEBKIT.md` по итогам S3.
- i18n: `locales/en.json` (источник) + `ru.json`, плоские ключи, `t(key, {n})` с плюрализацией; язык: настройка →
  язык консоли (если S7 успешен) → `navigator.language`; CI-чекер полноты/неиспользуемых. Новый язык = файл.
- Иконки: SVG-спрайт (монохром под акцент) + PNG иконок известных payload'ов (только для сигнатур в базе); emoji не
  используем (шрифтов на консоли нет).

### 5.2 Правила для WebKit консоли (из опыта Transmission)
Свои диалоги/тосты/выпадающие списки (без alert/confirm/native select); на консоли (UA `PlayStation` →
`html.ps5-console`) ссылки в том же окне, иначе — в новой вкладке; fetch только к своему origin; анимации ≤200 мс
(transform/opacity), отключаемые; первый рендер из одного `GET state`, SSE после отрисовки.

### 5.3 D-pad и ТВ
Один видимый фокус (кольцо 4 px + scale 1.06); свой spatial-nav (Arrow* → ближайший по проекции/отклонению),
Enter — действие, F2 (Square) — меню плитки, Escape — назад; Options/прочие коды — спайк S4. Плитка ≥192×108 CSS-px
при 1080p, шрифт ≥20 px, safe-area 5%; ТВ 6 / планшет 4 / телефон 2 колонки; размеры S/M/L; 4K через DPR.
Порядок: на PS5 — режим «переместить» кнопками ↑↓, на телефоне — ещё и drag-and-drop.

### 5.4 Дизайн и кастомизация
Минимализм, тёмная по умолчанию + светлая + авто; плоские скруглённые карточки (иконка, имя, host:port, статус).
Статус не только цветом: зелёный круг / серый контур / жёлтый ромб «проверка». Акцент — палитра + hex.
Фон: цвет, 6–10 своих SVG-паттернов с масштабом 50–300 % (свои → под GPL; Hero Patterns не берём — CC BY), своя
картинка: выбор на дисках консоли (серверный файловый браузер, `<input type=file>` в браузере PS5 не работает) или
загрузка с телефона (cover/contain/tile + затемнение). Цвет текста шапки: авто (WCAG-контраст) / свотчи / `#rrggbb`.
Встроенные фото убраны после теста M4 (docs/M4-NOTES.md). CI-проверка: у каждого ассета запись в CREDITS.md, фото нет.
Настройки (`#/settings`, карточки): внешний вид · плитки/группы/порядок · сеть (порт, интервалы, полный скан) ·
Payload Manager (статус API, проверить обновления) · ярлык · язык · система (экспорт/импорт, отчёт, рескан) · о проекте.

### 5.5 Разработка без консоли
`npm run dev` = esbuild watch + Node-мок REST/SSE с реалистичными сценариями (PM выключен, медленный update,
пропавший сервис); jsdom-тесты spatial-nav и редьюсера; скриншоты 1920×1080 и 390×844 на хосте (headless,
изолированный профиль — не Chrome пользователя).

## 6. Модель данных (схема 1)

```json
// signatures.json (в ELF; src-версия дополнительно хранит evidence[])
{ "schema_version": 1, "generated": "…", "sources": ["prosperostore", "pldmgr"],
  "signatures": [ { "id": "transmission", "name": {"en": "Transmission"}, "icon": "transmission",
    "titleid": "…", "ports": [{"port": 9091, "proto": "tcp"}], "url": "http://{host}:9091/transmission/web/",
    "kind": "http", "quiet": false,
    "match": { "process": "^transmission", "http": {"path": "/transmission/rpc", "status": 409,
               "headers": {"X-Transmission-Session-Id": ".+"}, "strong": true}, "version": null },
    "pm_id": "transmission-ps5", "confidence": "high", "verified": false, "source": "…", "version": "…" } ] }
```
```json
// config.json
{ "schema_version": 1, "rev": 12,
  "settings": { "port": 10000, "lang": "auto", "theme": "dark|light|auto", "accent": "#4f8cff", "tile_size": "m",
    "background": {"kind": "color|builtin|pattern|upload", "value": "…", "fit": "cover", "dim": 0.4},
    "health_interval_s": 5, "scan_interval_s": 60, "show_offline": true, "show_unknown": false,
    "scan": {"extra_ports": [], "exclude_ports": []} },
  "groups": [ {"id": "g1", "name": {"ru": "Медиа"}, "order": 0, "collapsed": false} ],
  "tiles": [
    {"id": "sig:transmission", "signatureId": "transmission", "pinned": true, "hidden": false, "order": 0,
     "groupId": "g1", "override": {}},
    {"id": "man:u1", "signatureId": null, "name": {"ru": "Мой сервис"}, "url": "http://{host}:8080/",
     "icon": "upload:u1.png", "check": {"type": "http|tcp|none", "port": 8080, "path": "/", "expect": [200, 401]},
     "pm_id": null, "pinned": true, "hidden": false, "order": 9, "groupId": null} ] }
```
`{host}` подставляет браузер (адрес, по которому открыта страница) — ссылки работают и на консоли, и с телефона.
Runtime-плитка в `state`: `{id, name, icon, url, state: online|offline|checking|unknown, rttMs, version, source,
pinned, hidden, order, groupId, actions: {open, launch, update, edit}}`. `state.json`: `{ports: {"9091": {sig,
since, lastSeen}}, unknown: [...], pldmgr: {...}}`. Ошибка API: `{"error": {"code", "detail"}}` + HTTP-статус.

## 7. Этапы

Консоль тестирует **владелец**; агенты гоняют хост-тесты и моки, сдают ELF (путь + sha256) и чек-лист.
Разработка локальная (без remote/CI до решения владельца): ветки в `git worktree`, локальные слияния в `main`
после `make test` + Docker-сборки. Этап закрыт: тесты зелёные + владелец отметил чек-лист на 12.60.
Оценки — рабочие дни агента, без ожидания проверки.

| M | Объём | Автотесты (агенты) | Дни |
|---|---|---|---|
| **M0 каркас + спайки** | Docker (SDK v0.50 + sha256), Makefile, check-imports, LICENSE, README, скелет `src/core` с хост-тестом; ELF «hello» на :10000; **пакет спайков S1–S7** (ниже) | Docker-сборка, check-imports, хост-юнит | 3–4 |
| M1 сервер + минимальный UI | http/api/json/config/sse, `GET state`/`events`, ручные плитки, health (tcp/http, гистерезис), lock-порт + fallback 10001–10009, лог; фронт: сетка, диалог плитки, spatial-nav, ru/en | хост-юниты (парсер, роутер, CSRF, миграции), 50 параллельных запросов, фаззинг парсера; мок + jsdom; i18n-чекер | 5–6 |
| M2 обнаружение + ярлык | proclist, (A' отклонён: S2 FAIL), быстрый скан, проба, тихие порты, реестр/закрепление/«Неизвестный»; стартовые 15–20 сигнатур вручную; ярлык (путь по итогам S6) | фейковые сервисы на localhost (HTTP/FTP/telnet + «elfldr», валящий тест при получении данных), таймауты, unit param.json, импорты (ярлык только через dynlib) | 5–7 |
| M3a конвейер сигнатур | §3.7, параллельно с M1–M4 в своём worktree | схема, мок-источник без сети, правила на фикстурах, кэш, проба против мок-ответов | 4–6 |
| M4 PM + кастомизация | pldmgr.c и кнопки; полный скан с прогрессом; темы/акцент/фоны/паттерны/загрузка/размеры/группы/порядок/иконки; экспорт/импорт | мок PM (все коды ошибок, медленный update, выключенный API), тесты загрузок, CREDITS-чекер, скриншоты | 5–6 |
| M5 релиз 0.1.0 | rest mode, watchdog, отчёт diag, производительность (первый рендер ≤300 мс, быстрый скан ≤3 с), запись в payloads.json/icons.json, README ru/en, CHANGELOG, NOTICES | полный прогон, проверка размера ELF | 3–4 |

Итого ~25–33 дня агента; критический путь M0 → M1 → M2; UI, M3a и PM-клиент идут параллельно
(worktree: `wt-ui`, `wt-signatures`, `wt-pldmgr`). Контракт между ветками — `docs/API.md` + схемы §6.

### M0: спайки для владельца (один тест-ELF + тест-страница)
Спайки — не код на консоли от агентов, а **пробный ELF `ps5-dash-probe.elf` + страница `/probe`**: владелец
загружает ELF, открывает страницу на PS5 и телефоне, нажимает «Запустить всё», затем «Скачать отчёт» →
кладёт `probe-12.60.json` в `docs/`. Каждый пункт пишет PASS/FAIL/данные в отчёт и лог.

| # | Что | Как проверяется | Влияет на |
|---|---|---|---|
| S1 | `sysctl KERN_PROC` — имена запущенных payload'ов | список в отчёте, владелец сверяет с запущенными | уровень A |
| S2 (**FAIL** на 12.60 → A' отклонён) | `KERN_PROC_FILEDESC` сокеты (LISTEN-порты) + `net.inet.tcp.pcblist` | порты по pid против известных (Transmission 9091 и т.п.); вызовы в отдельном потоке с таймаутом | A' или только B |
| S3 | Фичи WebKit: grid, CSS vars, flex-gap, `object-fit`, `EventSource`, `fetch`, `Intl.PluralRules`, `<input type=file>`, `localStorage`, DPR/разрешение | JS-детектор + визуальные эталоны, которые владелец отмечает | `docs/WEBKIT.md`, полифиллы |
| S4 | Коды клавиш: Arrow*, X, O, Square, Triangle, Options, L1/R1 | «нажмите по очереди» на странице | spatial-nav, меню |
| S5 | SSE живёт ≥10 мин и переживает rest mode | счётчик событий на странице | SSE vs polling |
| S6 | Ярлык в процессе (dynlib, без NEEDED): создать → открыть → удалить | кнопки на странице + вопрос «появился? открылся?» | ярлык в процессе или helper |
| S7 | Язык консоли через dlsym (опционально) | значение в отчёте | автоязык |
| S8 | PM с нашего сервера: `info`/`status` (без мутаций) | ответ в отчёте | кнопки M4 |

Чек-лист M0 (≈30 мин): ELF грузится через elfldr и через PM; повторная загрузка — одна копия; `/probe` открывается
на PS5 (`127.0.0.1:10000`) и с телефона; отчёт сохранён; ярлык создан и удалён.

### Чек-листы следующих этапов (PS5 12.60)
- **M1:** добавить/изменить/удалить плитку с PS5 (D-pad) и телефона; перезапуск payload'а — всё на месте; остановить
  чужой сервис — точка меняется ≤ интервал+1 с; при занятом 10000 — 10001 и уведомление; ru/en.
- **M2:** запустить 4–5 payload'ов (PM, Transmission, HSM, websrv, ftpsrv/etaHEN) → плитки появились и названы верно;
  остановить → offline; elfldr после скана работает (ELF грузится); ярлык создаётся при запуске и открывает дашборд.
- **M3a:** пройти `docs/signatures-review.md`; свои payload'ы есть в базе.
- **M4:** «Запустить» только у offline-установленного, после запуска исчезает; «Обновить» обновляет; API PM выключен →
  подсказка; полный скан не роняет консоль/сервисы; фоны (встроенный, паттерн, свой) на ТВ и телефоне; экспорт → сброс → импорт.
- **M5:** rest mode → статусы свежие; два запуска подряд — одна копия; установка с нуля из каталога PM; отчёт скачивается.

## 8. Риски

| Риск | Вер. | Влияние | Митигация |
|---|---|---|---|
| WebKit 12.60 не тянет фичи | ср | выс | S3 до UI, target safari11, без фреймворка, `docs/WEBKIT.md` |
| Проба «чувствительного» порта (elfldr) | ср | выс | тихие порты, connect без данных, тест с «elfldr»-ловушкой |
| Ярлык вешает систему (импорты AppInstUtil) | ср | выс | dynlib без NEEDED, отдельный поток, S6; fallback helper |
| FILEDESC/pcblist урезаны или виснут | выс | низ | только обогащение; таймаут; скан B уже решение |
| Ложные сигнатуры (общий порт/заголовки) | ср | ср | ≥2 условий или strong, ручное «Это …», review low |
| Двойная копия после обновления | ср | ср | lock-порт: новая копия гасит старую |
| PM нет / API выключен / формат v2 | ср | низ | деградация без кнопок; работаем по v1 |
| Порт 10000 занят | низ | низ | 10001–10009, ярлык на фактический порт |
| Конфиг побит (питание) | низ | ср | tmp+rename+fsync, .bak, дефолты |
| Размер ELF | низ | низ | gzip, бюджет, фоны файлами при превышении |
| Лицензии кода/картинок | низ | ср | GPL-совместимые источники, CREDITS-чекер |
| Ярлык без jailbreak ведёт на мёртвую страницу | выс | низ | ожидаемо; в README |

## 9. Принципы репо

- Локально до первого релиза: `~/ps5-dash`, без remote/PR/CI; после появления remote — PR на `main`, по одному на
  логическую группу, без стеков.
- Conventional Commits; `VERSION` вручную не создаём/не правим — версию считает релизный процесс из коммитов.
- Автор и коммиттер `xyzroe <i@xyzroe.cc>` (глобальный config, без per-repo); проверка `git log -1 --format='%an <%ae> | %cn <%ce>'`.
- Коммитить только именованные файлы (без `git add -A`/`.`); артефакты сторов, кэш, `dist/`, логи — нет.
- Сборка только Docker (`build/build.sh`), SDK пин + sha256, свежий релиз проверять перед сборкой; хост-тесты `make test`.
- Workflows (когда появятся) — только актуальные мажоры actions (не Node 20), сверка `gh api …/releases/latest`.
- GPL-3.0-or-later: LICENSE, шапки, `THIRD_PARTY_NOTICES.md`, `CREDITS.md`.
- Каждая фича — с тестами; в сдаче честно: что проверено автотестами, что ждёт владельца.
- Не читать/писать чужие каталоги (`/data/pldmgr/`, autoloader) — только их API.

## 10. Открытые вопросы владельцу (новые)

1. TITLEID ярлыка `DASH10000` (проверим на коллизии в M3a) — ок?
2. Неопознанные открытые порты («Неизвестный сервис :порт») — скрывать по умолчанию (предложение) или показывать?
3. Запуск ELF в обход PM (через elfldr :9021) — подтверждаете, что вне v1?
4. Тест-ELF M0 (`ps5-dash-probe.elf` + страница `/probe` + отчёт JSON) — такой формат проверки устраивает?

## 11. Сравнение планов и принятые решения

| Тема | Opus v2 | GLM 5.4 | Итог и почему |
|---|---|---|---|
| Обнаружение | скан + сигнатуры; процессы — обогащение; pcblist — спайк в M3 | 3 уровня: процессы → скан → проба; pcblist — спайк M0 | **Слои A/B/C; A' отклонён по факту: S2 FAIL на 12.60 (FILEDESC — ошибка у 99/101 процессов, pcblist errno 2)**. Исходно: слои A/A'/B/C от GLM, проверка рано (S1/S2 в M0). Процессы не открывают порты, поэтому основа — B+C (решение владельца). FILEDESC реально работает на PS5 (`procinfo.c:272`, HSM), но для сокетов не проверен; pcblist нигде не используется → не закладываемся |
| Проба/health | probe GET /, score; health 15 с | ≥2 условия / strong, 5/30 с, гистерезис | **GLM**: меньше ложных срабатываний и мерцания |
| Тихие порты | явный список (elfldr, klog…) | нет | **Opus**: отправка данных на 9021 = загрузка мусора как ELF |
| Конвейер сигнатур | подробный A–E (по DECISIONS) | тот же + src/compiled, low не в релиз, 15–20 стартовых вручную | **Opus A–E + дополнения GLM** |
| PM Origin | «PM отвергает чужой Origin» | то же | **Подтверждено** `http_server.c:100-110`: cross-site/чужой Origin/Referer → 403; без них нужен `X-PLDMGR-Request: 1`. Только серверный прокси |
| PM кнопки | Запустить у online с подтверждением (вариант) | скрывать у online; actions считает сервер | **GLM + решение владельца 4**: скрывать; `actions` от сервера |
| Роль продукта | — | «панель поверх PM» | Только сетевые сервисы, ps5-dash ≠ PM (DECISIONS) |
| API | много мелких эндпоинтов (tiles/status/settings) | `GET state` + SSE-диффы, CSRF-маркер | **GLM-ядро** (один state, SSE-патчи, CSRF) + из Opus: info, shortcut, icons, rev-конфиг |
| Слои данных | один config.json | signatures / state.json / config с override | **GLM**: правки поверх сигнатур переживают обновление базы |
| Фронтенд | vanilla JS + esbuild, ≤60 КБ | Vite + TS + Preact (или чистый TS) | **TS + esbuild, без фреймворка**: типы для контракта API — от GLM; размер и отсутствие лишнего слоя на старом WebKit — от Opus. Vite + singlefile не нужен — esbuild даёт один бандл |
| Ярлык | в процессе, dlsym (Leonida) | отдельный helper (Transmission) | **В процессе, helper как fallback по S6**: оба проекта рабочие; `deeplinkUri=http://127.0.0.1:<port>/` подтверждён в обоих (`webui_shortcut.h:34`, `icon.cc:59`); в процессе проще, helper изолирует зависание |
| TITLEID | `PSDH10000` | `DASH00001` | `DASH10000` после проверки коллизий (вопрос 1) |
| M0 | каркас + hello-ELF | каркас + 7 спайков на консоли | **Спайки в M0**, но как тест-ELF + страница `/probe` + JSON-отчёт и чек-лист владельца (агенты консоль не трогают) |
| Порядок этапов | M1 сервер, M2 плитки, M3 скан, M5 PM+ярлык | M1 сервер+UI, M2 обнаружение+ярлык, M4 PM | **GLM**: ярлык раньше (решение «в v1», риск зависания — проверить рано) |
| Оценки | S/M/L | 25–33 дня | **Дни** (GLM), сверено с объёмом этапов |
| Риски | список | таблица с вероятностью | **Таблица GLM** + риски Opus (тихие порты, размер ELF) |
| Фоны/лицензии | Unsplash/Pexels, свои SVG, CREDITS-чекер | Unsplash/Pexels, CREDITS | **Opus** (с CI-проверкой; Hero Patterns не берём — CC BY) |
| Single-instance | lock-порт, «уже запущен» | новая копия гасит старую | **GLM**: обновление через PM не оставит старую копию |
| Процесс | PR/CI | локальные worktree-слияния до релиза | **GLM = DECISIONS** (локально, Docker, SDK v0.50) |
