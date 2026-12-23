# PS5 check (12.60) — combined checklist

The owner's current checklist for `build/ps5-dash.elf` (main: ux4 + recog4 + life4 + hwstat). Load the ELF over the
old build: settings and `state.json` stay, and the names of discovered services are updated by the very first scan (≤ 1 min).
The old stage checklists (M0–M4, ux3) and the separate UX4/RECOG4/LIFE4/HWSTAT files are in [archive/](archive/).
If something does not work: [TROUBLESHOOTING.md](TROUBLESHOOTING.md).

## 1. Tiles (ux4: one model, no "pin")
- [ ] 1.1 The old tiles are in place, including the formerly pinned ones; names, groups and icons did not change. The words
      "pin/unpin" are nowhere to be seen.
- [ ] 1.2 All tiles look the same: icon, name, status, "Launch" or "Stop" (if the payload is known) and "More".
      The Payload Manager icon is visible on discovered services a few seconds after start.
- [ ] 1.3 "More" (or □): Open, Launch/Stop, Edit, Move, Hide; for manually added ones — Delete.
- [ ] 1.4 Hide a tile → ✕ confirm → it is gone. Settings → Tiles → "Hidden tiles" → "Restore" → back on the home page.
- [ ] 1.5 Settings → "Full search" → discovered ones without a name are in the collapsed "Unrecognized" group at the bottom. "More" →
      "Edit" → change only the page or the icon → save: the name stays the same. Give it a name → the tile moves to the others.
- [ ] 1.6 In the edit form "Advanced" → "Discard my edits" returns the original look.
- [ ] 1.7 Move: arrows move, ✕ saves, ○ returns it to how it was.
- [ ] 1.8 Nowhere is there "ms", an address on the tile, or Payload Manager cards; its status is a line in "About".
- [ ] 1.9 Settings → "Data and maintenance": "Reinstall" looks the same and is in the same column as the other buttons.
- [ ] 1.10 Footer: "Created with ♥ by xyzroe © 2026 GPL-3.0" and "GitHub".
- [ ] 1.11 D-pad: all buttons are reachable on the home page and in settings; ○ closes the window, from settings — to the home page,
      on the home page — exit.
- [ ] 1.12 Phone: header buttons with labels; hold a tile and drag.

## 2. Recognition (recog4)
| # | Service running | Expected |
|---|---|---|
| 2.1 | Kraken Mount | Tile "Kraken Mount" → `:8097` |
| 2.2 | Transmission | A single Transmission tile → `:9091`, with a link button to `:9092` on it (`tile.links`); there is no separate unknown `:9092` |
| 2.3 | Transmission: stop only the daemon, keep the manager | The tile stays, the link to `:9092` works |
| 2.4 | LiveShell | LiveShell tile → `:9050`. **Full scan: LiveShell keeps working** (port 9049 is never opened) |
| 2.5 | ShadowMount+ instead of Kraken Mount | Tile "ShadowMountPlus" → `:10101` |
| 2.6 | Web File Manager, HSM, Leonida, Payload Manager | Tiles are in place |
| 2.7 | Unrecognized (full scan) | `:9295` — "Remote Play (system)"; the others get a name from the title/banner; "Possibly X (:port)" — only the port matched |
| 2.8 | Other payloads with a web page | A tile with a name; if not — send the data (section 5) |

While Kraken Mount is running, the ShadowMount+ port **will not appear**: Kraken answers on ShadowMount+'s API at `:8097` and on
`127.0.0.1:10101`, and ps5-dash does not scan loopback (decision 2026-12-20).

## 3. Launch and stop (life4)
- [ ] 3.1 **Slow launch.** Stop Transmission, then "Launch". "Starting…" immediately; "Available" no later than
      1–2 s after its page opens. Repeat with Home Screen Manager and web-file-mgr.
- [ ] 3.2 **Several times in a row.** Three rounds of "Stop" → "Launch" with one app: the tile becomes
      unavailable right after the port closes. Transmission may take up to 10 s to close ("Stopping…").
- [ ] 3.3 **Scan during launch.** "Launch", after 2–3 s a manual scan: "Starting…" is not disturbed.
- [ ] 3.4 **A manual scan updates everything.** Launch or close an app from Payload Manager, press scan: the status is correct
      after 1–3 s.
- [ ] 3.5 **Launch from Payload Manager** without ps5-dash: a tile with a known process switches to "Starting…" by itself
      in about 3 s, then to "Available".
- [ ] 3.6 **Protection.** Payload Manager and elfldr have no "Stop" button.
- [ ] 3.7 **After rest mode**, if possible: one round of "Stop" → "Launch".

"Failed to start" = no response for 60 s, the process exited, or Payload Manager returned an error (`stateReason`). If the service
responds later, the tile becomes available by itself.

## 4. "PS5 Status" page (hwstat)
Sensors are read only while the page is open.
- [ ] 4.1 **Open**: "PS5 Status" in the header. Numbers within 1–2 s, CPU load after 3 s, process shares after 3–6 s.
      The D-pad moves through the cards and scrolls the page, ○ returns to the tiles.
- [ ] 4.2 **In the menu, no game** (from a phone). Reference for 12.60: CPU 43–46 °C, fan ≈10 %, SoC ≈7 W, GPU 900 MHz,
      "No game running".
- [ ] 4.3 **In a game**. Reference: fan ≈19 %, SoC ≈30 W, GPU 1800–2150 MHz, 3.2 GHz on the cores, title id correct,
      game memory a few GB. Minimize the game: "No game running" is acceptable.
- [ ] 4.4 **Comparison with the probe** (H8–H12, H15, H16, same scene): ±2 °C, ±1 % fan, ±10 % power. Drives — as in
      "Settings → Storage" (±1 GB); with and without a USB drive (the drive appears within a minute).
- [ ] 4.5 **30 minutes in a game** with the page open: no crashes, stutters, the fan is not louder than usual.
- [ ] 4.6 **Close the page**, wait 15 s: the log shows `hw: polling stopped after N polls, X ms on average, Y ms at most,
      period 3 s`. Normal is X ≤ 30; `period 6 s` = the ticks were slow.
- [ ] 4.7 **Rest mode** with the page open: after waking, CPU load is first "…", without jumps.
- [ ] 4.8 **Settings → System → "PS5 Status": No** — the menu item disappears; "Yes" — it comes back.
- [ ] 4.9 If at the bottom "Some sensors were disabled after a failure": launch again — the other sensors work. Press "Check
      again" only if you are ready for another crash.

## 5. What to send
1. `http://<ip>:10000/api/v1/state` after a full scan with the services running, and `http://<ip>:10000/api/v1/diag`.
2. `/data/ps5-dash/log/ps5-dash.log` (lines `lifecycle:`, `stop:`, `hw:`); the files `/data/ps5-dash/hw-skip.txt` and
   `hw-inflight.txt`, if present.
3. For an unidentified service: the payload's name and what opens on its port (`discovery.title` is already in state).
4. If a stop failed: what the tile showed and what is visible in Payload Manager → Active Processes. The important lines are
   `stop: N stopped (… by SIGKILL, … stuck in exit)`.
5. Screenshots of "PS5 Status" in the menu and in a game. The log has no serial numbers, title ids or process names.
