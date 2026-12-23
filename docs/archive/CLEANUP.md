# Cleanup (ux3, owner: "everything unneeded goes, in the design and in the backend code")

| Removed | Where | Why |
|---|---|---|
| Update checking: `POST tiles/{id}/update`, `POST pm/refresh`, `status?refresh=1`, `T_UPDATE`/`T_REFRESH`, update task results (`updated`, `version`, `previous_version`) | pldmgr.c/h, api.c | owner: not our task; PM itself shows updates |
| Version fields: `tile.version`, `tile.pm.{installed_version, latest_version, update_available, stale}`, slot `{installed_version, latest_version, update_available, updatable, reason, stale}`, `pldmgr.{refreshed_at, refreshing}`, `actions.update` | API, schemas, types.ts | same; slots keep only `{slot, kind}` (copy choice for launch) |
| UI: «Обновить до vX», version badge, «Проверить обновления», update toasts/progress, 17 i18n keys | pm.ts, views.ts, locales | same |
| Check type `tcp` (`CHECK_TCP`, `health_check_tcp`, form option) | config.c/h, health.c/h, registry.c, discovery.c, api_disc.inc, dialog.ts | one robust `http` check covers non-HTTP services (accepted = alive); old `tcp` is read as `http` |
| Address/URL field in the tile form, `tile.url_hint`, `tile.port_ph`, `tile.port_hint`, free-text PM id | dialog.ts, locales | host is always `{host}`; port + path; PM binding chosen from PM's catalog |
| F3/Options handling (`KeyAction 'settings'`, nav handler, preventDefault, hints) | keys.ts, nav.ts, main.ts, M4-NOTES | owner: Options belongs to the browser |
| `scan.filedesc` ("off" kept only for the schema) | discovery.c, API.md, state.schema.json | level A' was rejected (S2 FAIL); nothing reads it |
| Probe-only spikes S1/S2a/S2b/S6 compiled into the main ELF | platform_ps5.c (`#ifdef PS5DASH_PROBE`) | only the probe ELF calls them; host stubs stay for test_core |
| S7 leftover comment | platform_ps5.c | spike removed long ago |
| `LANGS`, `getInputMode`, glyph `close` | i18n.ts, nav.ts, h.ts | never used |
| Old picker API `pickConsoleFile`, row kind `pic` | picker.ts | one general `pickConsole` (open picture/json, save) |

Checked and kept: no `501`/`h_not_impl` stubs exist any more (the status text in http.c stays for completeness);
all 9 SVG patterns are offered in the UI; `icon0.png` is the shortcut icon; `assets/` covered by credits-check;
the probe ELF keeps every spike; M5 items (rest mode, watchdog, diag) untouched. i18n-check fails on unused keys.

## ux4 (one tile model, declutter; reasons per screen: docs/UX-AUDIT.md)

| Removed | Where | Why |
|---|---|---|
| "Pin": `POST discovered/{id}/pin`, `tile.{pinned, source}`, `actions.{pin, unpin, edit}`, config `pinned`, invented name "Service :port", pin icon/marks | api.c, api_disc.inc, config.c, UI | owner: every tile is the same; edits are stored by `PATCH` |
| `tile.rttMs`, SSE events for a changed response time, "N ms" | api.c, registry.c, UI | owner: not shown; `health_t.rtt_ms` stays inside health.c |
| Payload Manager card; `pldmgr.{reachable, enabled, api, version, detail, host, port, checked_at, catalog}` | pm.ts, pldmgr.c | owner: one line in "About" is enough |
| `settings.show_unknown`; `discovery.{unknown, new, self, firstSeen, lastSeen}` | config, api_disc.inc | unknown services have their own folded group; nothing read the rest |
| Edit mode, "new" badge, host:port on tiles, online/offline counters, "Online"/"Polling" label, "Inactive" group, group item of the tile menu, Delete in the form | UI | duplicates or technical details |
| Settings: check interval (still in the API), platform, number of signatures, language in "About", contrast ratio, "Saved" toasts | UI | same |
| `saveLayout` through `GET`+`PUT config` | order.ts | `PUT layout` also works for found services |
| `countByState`, `inactiveTiles`, `isFound`, `newBadge`, `pinTile`, `unpinTile`, `chooseGroup` and 45+ i18n keys | web/src, locales | unused after the above |
