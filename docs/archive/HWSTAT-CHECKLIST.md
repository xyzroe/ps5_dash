# HWSTAT-CHECKLIST: checking the "PS5 Status" page on the console

Only `ps5-dash.elf` is needed (probe — the version you already have, for comparison). Sensors are read only while the page is open.

1. **Open**: start the ELF, press "PS5 Status" in the header. Numbers within 1–2 s, CPU load after 3 s, process shares
   after 3–6 s. The D-pad moves through the cards and scrolls the page, ○ returns to the tiles.
2. **In the PS5 menu, no game** (from a phone). Reference from the 12.60 run: CPU 43–46 °C, fan ≈10 %, SoC ≈7 W,
   GPU 900 MHz, "No game running".
3. **In a game** (from a phone). Reference: fan ≈19 %, SoC ≈30 W, GPU 1800–2150 MHz, 3.2 GHz on the cores, title id correct,
   game memory a few GB. Minimize the game: "No game running" is acceptable.
4. **Comparison**: H8–H12, H15, H16 in the probe and the page in the same scene. Tolerance: ±2 °C, ±1 % fan, ±10 % power.
   Drives — as in "Settings → Storage" (±1 GB); with and without a USB drive (the drive appears within a minute).
5. **30 minutes in a game** with the page open: no crashes, stutters, the fan is not louder than usual.
6. **Close the page**, wait 15 s. The log should show the line
   `hw: polling stopped after N polls, X ms on average, Y ms at most, period 3 s`. Normal: X ≤ 30; `period 6 s` = the ticks were slow.
7. **Rest mode** with the page open, if the console wakes from it: after waking, CPU load is first "…", without jumps.
8. **Settings → System → "PS5 Status": No** — the menu item disappears; "Yes" — it comes back.
9. If the dashboard crashed or at the bottom of the page "Some sensors were disabled after a failure": launch again, open the page — the other
   sensors work. Press "Check again" only if you are ready for another crash.

**Send**: `/data/ps5-dash/log/ps5-dash.log` (lines `hw:`), screenshots of the page in the menu and in a game, the files
`/data/ps5-dash/hw-skip.txt` and `hw-inflight.txt`, if present. The log has no serial numbers, title ids or process names.
