# LIFE4: checking launch, stop and status on the PS5 (12.60)

Build: `build/ps5-dash.elf` (branch `life4`). The new tile design is done by `ux4`; here only the state texts.

## Check
1. **Slow launch.** Stop Transmission, then "Launch". "Starting…" immediately; "Available" no later than
   1–2 seconds after its page opens. Repeat with Home Screen Manager and web-file-mgr.
2. **Stopping several times in a row.** Three rounds of "Stop" → "Launch" with one app. Each time the tile
   becomes unavailable right after the port closes. Transmission may take up to 10 seconds to close
   ("Stopping…"): it saves its state.
3. **Scan during launch.** Press "Launch", after 2–3 seconds a manual scan. The "Starting…" state is not disturbed.
4. **A manual scan updates everything.** Launch or close an app from Payload Manager, press scan: the status is correct
   within 1–3 seconds.
5. **Launch from Payload Manager** without ps5-dash: the tile of an app with a known process switches to "Starting…" by itself
   in about 3 seconds, then to "Available".
6. **Protection.** Payload Manager and elfldr have no "Stop" button.
7. **After rest mode**, if possible: one round of "Stop" → "Launch".

A tile "Failed to start" means: no response for 60 seconds, the process exited, or Payload Manager returned an error.
If the service responds later, the tile becomes available by itself.

## Send
- `/data/ps5-dash/log/ps5-dash.log` (lines `lifecycle:`) and `http://<ip>:10000/api/v1/diag`;
- if a stop failed: what the tile showed and what is visible in Payload Manager → Active Processes.

The lines `stop: N stopped (… by SIGKILL, … stuck in exit)` matter: they show whether hung processes remain on 12.60.
