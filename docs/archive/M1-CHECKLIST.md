# M1 — manual owner check (PS5 12.60 + phone)

ELF: `build/ps5-dash.elf` (sha256 in the agent's report). Load as usual (elfldr :9021 / Payload Manager).
Logs: `/data/ps5-dash/log/ps5-dash.log` (ring 1 MB × 3). Report: Settings → System → "Diagnostic report".

## Start
- [ ] After loading — the notification `ps5-dash <version>: http://<IP>:10000/`.
- [ ] Open the address in the console browser and on the phone — an empty panel "No tiles yet…", the "Online" indicator (green dot).
- [ ] Reloading the same ELF: the old copy leaves, the new one takes 10000 (in "About" port 10000; in Diagnostics `took_over: true`).
- [ ] Occupy 10000 with someone else's service (or leave another payload on 10000), load — port 10001, the notification "(port busy, fallback)" and a yellow banner in the UI.
- [ ] If the port could not be taken at all — the notification "ps5-dash NOT started: …" (checking is optional).

## Tiles (PS5, D-pad only)
- [ ] "Add": name, address `http://{host}:<port>/` of a known service (e.g. Payload Manager 8084, ftpsrv 2121 + TCP check). Save — the tile appeared, within ≤5 s "Running · N ms".
- [ ] Arrows move around the grid and into the header; the focus ring is visible; Enter opens the service in the same window.
- [ ] Square (if the browser sends F2) or "Edit" mode → Enter: change name/port, delete (with confirmation). Circle/Escape closes the dialog.
- [ ] Text input into the dialog fields from the on-screen keyboard works; a validation error is shown as text (empty name, address not `http://`).
- [ ] Write down: which key codes Square/Options produce (for S4, if not done yet).

## Tiles (phone)
- [ ] The same from the phone: add, edit, delete; the change is immediately visible on the PS5 (without reloading the page).
- [ ] The tile link opens in a new tab with the console IP instead of `{host}`.

## Statuses
- [ ] Stop the service the tile points to — the dot becomes a gray outline "Unavailable" within ≤ interval + ~3 s (by default ≤ 8 s).
- [ ] Start it again — "Running" within ~30 s (unavailable ones are checked every 30 s).
- [ ] Settings → "Check interval" 10 — is saved.

## Persistence
- [ ] Reload the payload (load the ELF again) — all tiles and settings are in place.
- [ ] Restart the console, load again — everything is in place (`/data/ps5-dash/config.json`, with `config.json.bak` next to it).
- [ ] Export settings → delete a tile → Import (on the phone, file) — the tile came back.

## Language/look
- [ ] Settings → Language: Russian/English — the interface switches immediately; "Auto" — by the browser language.
- [ ] Light/dark theme, tile size S/M/L — on the TV (1080p and 4K) the text is readable, there are margins from the screen edges, nothing is cut off.
- [ ] Phone (portrait): 2 columns, header buttons as icons, the dialog fits.

## What to send the agent in case of a problem
The diagnostic report (Settings → System) or `/data/ps5-dash/log/ps5-dash.log`, a photo of the screen, the version from "About".
