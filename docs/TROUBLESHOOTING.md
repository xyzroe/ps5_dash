# Troubleshooting

First collect the two files every report needs: `http://<console-ip>:10000/api/v1/diag` (attachment
`ps5-dash-diag.json`: server info, notices, tile count, SSE clients, last 32 lifecycle events, `log` = this run's log file, `log_prev` = the previous run's) and the log
`/data/ps5-dash/log/ps5-dash.log` (current run) and `ps5-dash.log.prev` (previous run; replaced at every start). Both contain no serial numbers or other console identifiers.

## Port 10000 is busy
Notice: *"Port 10000 is busy, for now the dashboard works on port 1000N"*. An older ps5-dash on 10000 is replaced
automatically (by process name, then `POST /api/v1/shutdown`); only a **foreign** service on 10000 moves the dashboard to
the first free port of 10001–10009 (`server.fallback_port` in `GET state`/`info`). It moves back by itself when 10000
is freed. Otherwise stop the other payload or restart the console. The home-screen shortcut follows the actual port.

## Home-screen shortcut missing or opens the wrong address
The shortcut `DASH10000` is created at every start (in its own thread; a hang never blocks the dashboard). If it
is missing or points to an old IP/port: Settings → Data and service → **Reinstall** (`POST /api/v1/shortcut
{"action":"reinstall"}`); the result is shown in `GET shortcut` / state `shortcut`. A new console IP is picked up
at the next start. Log lines start with `shortcut:`.

## LiveShell stops during a scan / port 9049
LiveShell quits when anything connects to its port 9049. ps5-dash never connects to 9049 on any path (scan, probe,
health, links, manual tiles); its tile uses `:9050`. If LiveShell still stops, check that the ELF is current
(`GET info` → `version`) and send the log. A hand-added tile pointing at 9049 gets no status check.

## Payload Manager errors
- **"Payload Manager itself cannot be managed"** (`not_allowed`): PM refuses actions on itself; expected, PM and
  elfldr have no Stop either.
- `pm_unavailable` / `pm_timeout`: PM is not running or not answering on `<console-ip>:8084`; start it and wait up
  to 10 min or restart ps5-dash (PM info is refreshed then).
- `pm_api_disabled` / `api_disabled`: turn on the API in Payload Manager's settings. `pm_too_old`: update PM.
- `not_installed`, `not_in_catalog`, `ambiguous_slot`: bind the tile to another payload (More → Edit) or pick a copy.
- Stop errors (`stop_refused`, `stop_failed`, `not_stoppable`): ps5-dash only stops processes matched safely by the
  signature; a process stuck in exit on 12.60 is reported as `stuck`. See `stop:` lines in the log.

## A service is not found or has a wrong name
Run Settings → **Full search**. Unrecognised services appear in the collapsed "Unrecognised" group with a title or
banner guess; give the tile a name and it moves to the main grid. Services listening only on 127.0.0.1 are not
seen (the dashboard uses the console's LAN address only). Send `GET state` (field `discovery.title`) and the payload
name so a signature can be added.

## A tile says "Did not start"
No answer within 60 s, the process ended, or Payload Manager returned an error (`stateReason`). The tile turns
online by itself if the service answers later. `lifecycle:` lines in the log and `lifecycle` in diag show the steps.

## PS5 status page: sensors switched off
After a crash or hang in a sensor reader, that sensor is skipped (`/data/ps5-dash/hw-skip.txt`); the page shows
"Some sensors were switched off after a failure". "Check again" (`POST /api/v1/hw/reset`) retries them. The page can
be disabled in Settings → System.

## Log files
Only two files exist: `ps5-dash.log` (this run) and `ps5-dash.log.prev` (the run before; overwritten at the next start).
The current file is capped at 512 KB: when it grows past that, the middle is cut and the first 200 lines of the run
and the newest ~256 KB stay (a `[ ... bytes of older log dropped ... ]` marker shows the cut). Repeating lines are
summarised: a quick scan that finds nothing new is logged once per 10 minutes, and `health:` changes of one tile are
limited to 4 per 10 minutes (`N similar lines suppressed` follows).
