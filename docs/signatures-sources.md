# Signature sources (the `tools/catalog-scan/` pipeline)

The pipeline runs on the host/in CI, not on the console. Node ≥ 20, no npm dependencies; the network is used only through
`gh` (a single token: keyring `gh` / Keychain `github-pat`), `git clone`, and a `curl`-equivalent `fetch` for index.json.

## Connected sources (`tools/catalog-scan/sources/*.mjs`)

| id | What | From | Entries (2026-12-19) | Provides |
|---|---|---|---|---|
| `prosperostore` | ProsperoStore | `darkxex/ps5-homebrew-catalog` `apps/<TITLEID>.json` + `https://prosperostore.net/api/v1/index.json` | 309 (286 in index + 23 shared) | titleid, source_repo, artifact_url, sha256 |
| `solanum` | Solanum store | `Oliv3rmoon/Solanum-Catalog` `catalog.json` | 155 (overlaps heavily with ProsperoStore) | title_id, repo, pinned release sha256 |
| `pldmgr` | Payload Manager, official repository | `https://itsplk.github.io/ps5-payloads-mirror/payloads.json` | 42 | `pm_id` (= `id` or `slot_slug(name)`, as in PM `repository.c`) |
| `local` | Local projects | `~/ps5work/*` (git repositories, scanned in place) | 10 (3–4 after dedup) | pm_id from the project's `payloads.json` |
| `ps5elfs` | PS5-elfs (MIT) | `morsyfadl/PS5-elfs` `dashboard/tools/known_payloads.json` | 20 | ports and titles of web pages, maintained by hand |
| `github` | GitHub search | `search/repositories` by keywords (`sources/github.mjs` QUERIES), ≥ 3★, filter for PC programs and spam | depends on the search | payloads that are not in the stores |
| `mock` | Test | `tools/catalog-scan/test/fixtures/mock/` | 5 | no network |

Checked and **not** connected: `Yahballon/JB_STORE` (only a README and screenshots, no catalog).

Adapter interface: `list(opts) → [{titleid, name, kind, category, description, version, source_repo,
artifact_url, sha256, icon_url, pm_id?, extra?}]`. A new store = a new file in `sources/` + a line in `cli.mjs collect()`.

## Stages

- **A ingest** (`lib/normalize.mjs`): normalization, dedup by GitHub repo / titleid (the first source
  takes priority, the others add `pm_id` and empty fields), prefilter: everything except games with no network words
  in the description (descriptions often say nothing about a server — etaHEN, HSM).
- **B scan** (`lib/scan.mjs`, `lib/rules.mjs`): a shallow clone at the version tag (`v` variants, then the default
  branch) into a new empty directory `$CATALOG_SCAN_WORK/src/<id>` (default `/tmp/ps5dash-cs`, inside the
  repo is forbidden), nothing is executed, the clone is deleted after the scan. No sources → the artifact:
  sha256 check, `unzip`, `strings` on ELF/SELF/eboot; confidence ≤ medium.
  Rules: `#define *PORT*`, `htons(N)`, `*port* = N`, `listen/bind(...N)`, `http://<ip|localhost|{host}>:N`,
  README "port N" / `:N`. The elfldr ports 9020/9021 are not credited to an application.
- **Confidence** (`lib/confidence.mjs`): README + code = high; code in a file with a server API (`listen(`,
  `MHD_start_daemon`, `mg_http_listen`, …) in ≥2 files = high; one of them = medium; binary strings /
  weak hints = low. Entry class: `service` (1–3 ports ≥ medium and a server API present) / `ambiguous` / `none`.
- **Fingerprints** (`lib/fingerprint.mjs`, RECOG4): page `<title>` from the sources → `match.titles`; `title_strong` if
  the title names the application itself (then it identifies on any port); a name from `SYS_thr_set_name` / the .elf name → `match.process`.
  Forks with the same port and title are merged into one signature (`aliases` in src).
- **C** (`lib/shards.mjs`): ambiguous entries → shards of 18 entries with trimmed evidence
  (`$WORK/shards/shard-NN.json` + `output.schema.json`). Verdicts (LLM or human) are folded into
  `data/signatures.overrides.json` (`verdictsToOverrides`).
- **D** cache `tools/catalog-scan/.cache/` (gitignore): scan result keyed by `titleid+version+sha256`,
  `gh api` responses with ETag (`If-None-Match`); ≤ 1 request/s, backoff on 403/429/5xx (Retry-After, X-RateLimit-Reset).
- **E** `docs/signatures-review.md` — low/medium entries for the owner to check on 12.60.

## Files

- `data/signatures.overrides.json` — manual decisions (stage C review): `overrides[<titleid|pm_id>]` =
  `{drop}` or signature fields (`ports`, `kind`, `path`, `confidence`, `verified`, `note`, `match`…);
  `extra[]` — signatures that are not in the stores.
- `data/signatures.src.json` — the full result with `evidence[]` (file:line, rule, snippet).
- `data/signatures.json` — compact, for the ELF: without evidence/notes and empty fields. `low` is included: a port by itself
  identifies nothing (`docs/API.md`, Discovery); a title, heading, banner or process is needed.

## Running

```sh
cd tools/catalog-scan
node --test test/                       # unit tests + mock pipeline, no network
node cli.mjs scan                        # all sources online (gh + git), 20–40 min the first time
node cli.mjs scan --catalog-dir D --index F --pm-file F --solanum-file F   # with pre-downloaded catalogs
node cli.mjs build                       # overrides + scan → data/signatures*.json, docs/signatures-review.md
node cli.mjs titleid DASH10000           # check shortcut ID collisions
```

## ps5-dash shortcut ID: `DASH10000` — confirmed

Format `^[A-Z]{4}\d{5}$`. IDs taken in the stores (2026-12-19, 304 unique in ProsperoStore + Solanum):
286 with the Sony prefix `PPSA` (homemade, often conflicting with each other — index.json has `conflicts_with`),
the rest use their own prefixes (`ANDL`, `CHRM`, `PRWB`, `PSPL`, `FAKE`…). Our projects: HSM `PPSA97979`,
Leonida `LNDA01986`, Transmission `TRNS00001`; Leonida patches `PPSA38500` (a game). The `DASH` prefix is not used
anywhere, `DASH10000` is free, and it is not a Sony prefix (it will not clash with real games). The check is repeated with
`node cli.mjs titleid DASH10000` after every run.

## Owner's console services (RECOG4, 2026-12-22)

| Service | Port | Marker | Source |
|---|---|---|---|
| Kraken Mount | 8097 | title `Kraken Mount v…`, process `kraken-mount.elf` | `quer3q/kraken-mount` `src/web.rs:15`, `src/ui.html:6`, `ps5/entry.c:7` |
| Kraken Mount, copy of the ShadowMount+ API | 10101, 127.0.0.1 only, `/api/v1/` only | not visible via the LAN address | same place, `src/web.rs:413,471` |
| ShadowMountPlus | 10101 (0.0.0.0, changeable in `config.ini`) | title `ShadowMount+ Library`, process `shadowmountplus.elf` | `drakmor/ShadowMountPlus` `include/sm_api_protocol.h:5`, `web/index.html:7`, `src/main.c:44` |
| Transmission | 9091; child 9092 (if taken → the next one) | `X-Transmission-Session-Id`; title `Transmission for PS5: settings` | `Transmission-PS5` `src/ps5tm_cfg.h:39`, `src/manager/page/index.html:4` |
| LiveShell | 9050 | title `LiveShell Engine` | `liveshell.hpp:10` |
| LiveShell, stop port | **9049: do not connect** | any connection stops LiveShell | `liveshell.hpp:11`, `liveshell_daemon.cpp` `stop_thread` |
| Remote Play (system) | 9295 | process `SceRemotePlay` | `streetpea/chiaki-ng` `lib/src/session.c:29` |

Considered and not done: correlating a "new port ↔ new process" by time (a quick scan sees only known ports,
and a full one is too infrequent to match the moment of launch) and a favicon hash (the title distinguishes pages more reliably).
