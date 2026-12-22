# Источники сигнатур (конвейер `tools/catalog-scan/`)

Конвейер запускается на хосте/в CI, не на консоли. Node ≥ 20, без npm-зависимостей; сеть — только
`gh` (один токен: keyring `gh` / Keychain `github-pat`), `git clone`, `curl`-эквивалент `fetch` для index.json.

## Подключённые источники (`tools/catalog-scan/sources/*.mjs`)

| id | Что | Откуда | Записей (2026-12-19) | Даёт |
|---|---|---|---|---|
| `prosperostore` | ProsperoStore | `darkxex/ps5-homebrew-catalog` `apps/<TITLEID>.json` + `https://prosperostore.net/api/v1/index.json` | 309 (286 в index + 23 shared) | titleid, source_repo, artifact_url, sha256 |
| `solanum` | Solanum store | `Oliv3rmoon/Solanum-Catalog` `catalog.json` | 155 (сильно пересекается с ProsperoStore) | title_id, repo, pinned release sha256 |
| `pldmgr` | Payload Manager, официальный репозиторий | `https://itsplk.github.io/ps5-payloads-mirror/payloads.json` | 42 | `pm_id` (= `id` или `slot_slug(name)`, как в PM `repository.c`) |
| `local` | Локальные проекты | `~/ps5work/*` (git-репозитории, сканируются на месте) | 10 (после дедупа 3–4) | pm_id из `payloads.json` проекта |
| `ps5elfs` | PS5-elfs (MIT) | `morsyfadl/PS5-elfs` `dashboard/tools/known_payloads.json` | 20 | порты и title веб-страниц, ведётся вручную |
| `github` | Поиск GitHub | `search/repositories` по ключевым словам (`sources/github.mjs` QUERIES), ≥ 3★, фильтр ПК-программ и спама | зависит от поиска | payload'ы, которых нет в сторах |
| `mock` | Тестовый | `tools/catalog-scan/test/fixtures/mock/` | 5 | без сети |

Проверены и **не** подключены: `Yahballon/JB_STORE` (только README и скриншоты, каталога нет).

Интерфейс адаптера: `list(opts) → [{titleid, name, kind, category, description, version, source_repo,
artifact_url, sha256, icon_url, pm_id?, extra?}]`. Новый стор = новый файл в `sources/` + строка в `cli.mjs collect()`.

## Этапы

- **A ingest** (`lib/normalize.mjs`): нормализация, дедуп по GitHub-репо / titleid (первый источник
  приоритетнее, остальные добавляют `pm_id` и пустые поля), предфильтр: всё, кроме игр без сетевых слов
  в описании (описания часто молчат о сервере — etaHEN, HSM).
- **B scan** (`lib/scan.mjs`, `lib/rules.mjs`): shallow clone на теге версии (`v`-варианты, затем default
  branch) в новый пустой каталог `$CATALOG_SCAN_WORK/src/<id>` (по умолчанию `/tmp/ps5dash-cs`, внутри
  репо запрещено), ничего не исполняется, клон удаляется после скана. Нет исходников → артефакт:
  проверка sha256, `unzip`, `strings` на ELF/SELF/eboot; уверенность ≤ medium.
  Правила: `#define *PORT*`, `htons(N)`, `*port* = N`, `listen/bind(...N)`, `http://<ip|localhost|{host}>:N`,
  README «port N» / `:N`. Порты elfldr 9020/9021 приложению не засчитываются.
- **Уверенность** (`lib/confidence.mjs`): README + код = high; код в файле с серверным API (`listen(`,
  `MHD_start_daemon`, `mg_http_listen`, …) в ≥2 файлах = high; одно из них = medium; строки бинарника /
  слабые намёки = low. Класс записи: `service` (1–3 порта ≥ medium и есть серверный API) / `ambiguous` / `none`.
- **Отпечатки** (`lib/fingerprint.mjs`, RECOG4): `<title>` страниц из исходников → `match.titles`; `title_strong`, если
  заголовок называет само приложение (тогда опознаёт на любом порту); имя из `SYS_thr_set_name` / имени .elf → `match.process`.
  Форки с тем же портом и title сливаются в одну сигнатуру (`aliases` в src).
- **C** (`lib/shards.mjs`): неоднозначные → шарды по 18 записей с обрезанным evidence
  (`$WORK/shards/shard-NN.json` + `output.schema.json`). Вердикты (LLM или человек) сводятся в
  `data/signatures.overrides.json` (`verdictsToOverrides`).
- **D** кэш `tools/catalog-scan/.cache/` (gitignore): результат скана по ключу `titleid+version+sha256`,
  ответы `gh api` с ETag (`If-None-Match`); ≤ 1 запрос/с, backoff на 403/429/5xx (Retry-After, X-RateLimit-Reset).
- **E** `docs/signatures-review.md` — low/medium для проверки владельцем на 12.60.

## Файлы

- `data/signatures.overrides.json` — ручные решения (ревью этапа C): `overrides[<titleid|pm_id>]` =
  `{drop}` или поля сигнатуры (`ports`, `kind`, `path`, `confidence`, `verified`, `note`, `match`…);
  `extra[]` — сигнатуры, которых нет в сторах.
- `data/signatures.src.json` — полный результат с `evidence[]` (файл:строка, правило, сниппет).
- `data/signatures.json` — компактный для ELF: без evidence/notes и пустых полей. `low` входит: порт сам по себе
  ничего не опознаёт (`docs/API.md`, Discovery), нужен title, заголовок, баннер или процесс.

## Запуск

```sh
cd tools/catalog-scan
node --test test/                       # юнит-тесты + мок-конвейер, без сети
node cli.mjs scan                        # все источники онлайн (gh + git), 20–40 мин первый раз
node cli.mjs scan --catalog-dir D --index F --pm-file F --solanum-file F   # с заранее скачанными каталогами
node cli.mjs build                       # overrides + scan → data/signatures*.json, docs/signatures-review.md
node cli.mjs titleid DASH10000           # проверка коллизий ID ярлыка
```

## ID ярлыка ps5-dash: `DASH10000` — подтверждён

Формат `^[A-Z]{4}\d{5}$`. Занятые ID в сторах (2026-12-19, 304 уникальных в ProsperoStore + Solanum):
286 с префиксом Sony `PPSA` (самодельные, часто конфликтуют между собой — в index.json есть `conflicts_with`),
остальные — собственные префиксы (`ANDL`, `CHRM`, `PRWB`, `PSPL`, `FAKE`…). Наши проекты: HSM `PPSA97979`,
Leonida `LNDA01986`, Transmission `TRNS00001`; Leonida патчит `PPSA38500` (игра). Префикс `DASH` нигде не
занят, `DASH10000` свободен, не Sony-префикс (не пересечётся с реальными играми). Проверка повторяется
`node cli.mjs titleid DASH10000` после каждого прогона.

## Сервисы консоли владельца (RECOG4, 2026-12-22)

| Сервис | Порт | Признак | Источник |
|---|---|---|---|
| Kraken Mount | 8097 | title `Kraken Mount v…`, процесс `kraken-mount.elf` | `quer3q/kraken-mount` `src/web.rs:15`, `src/ui.html:6`, `ps5/entry.c:7` |
| Kraken Mount, копия API ShadowMount+ | 10101, только 127.0.0.1, только `/api/v1/` | не виден по LAN-адресу | там же, `src/web.rs:413,471` |
| ShadowMountPlus | 10101 (0.0.0.0, меняется в `config.ini`) | title `ShadowMount+ Library`, процесс `shadowmountplus.elf` | `drakmor/ShadowMountPlus` `include/sm_api_protocol.h:5`, `web/index.html:7`, `src/main.c:44` |
| Transmission | 9091; дочерний 9092 (занят → следующий) | `X-Transmission-Session-Id`; title `Transmission for PS5: settings` | `Transmission-PS5` `src/ps5tm_cfg.h:39`, `src/manager/page/index.html:4` |
| LiveShell | 9050 | title `LiveShell Engine` | `liveshell.hpp:10` |
| LiveShell, порт остановки | **9049: не подключаться** | любое подключение останавливает LiveShell | `liveshell.hpp:11`, `liveshell_daemon.cpp` `stop_thread` |
| Remote Play (система) | 9295 | процесс `SceRemotePlay` | `streetpea/chiaki-ng` `lib/src/session.c:29` |

Рассмотрено и не сделано: связь «новый порт ↔ новый процесс» по времени (быстрый скан видит только известные порты,
а полный слишком редок, чтобы сопоставить момент запуска) и хэш favicon (title различает страницы надёжнее).
