# M2 — manual owner check (PS5 12.60 + phone): discovery + shortcut

ELF: `build/ps5-dash.elf` (sha256 in the agent's report). Load as usual (elfldr :9021 / Payload Manager).
Log: `/data/ps5-dash/log/ps5-dash.log`; discovered services: `/data/ps5-dash/state.json`; diagnostics: Settings → System.
Important: all checks/links go to the **console interface IP**, not to 127.0.0.1 (the log has a `netif: <IP> (<name>)` line).

## Interface address
- [ ] The log has `netif: 192.168.x.y (eth0|wlan0…)`, not `loopback fallback`. The startup notification carries this IP.
- [ ] Settings → "Discovery" → "Console address" = the same IP. Tile links in the console browser (page opened
      via the shortcut) lead to `http://<IP>:<port>/`, not to 127.0.0.1.
- [ ] Rest mode → exit (or a network/IP change): within ≤10 s the log shows a new `netif:`, the shortcut is rewritten (see below), tiles are online again.
- [ ] In Payload Manager/the log the services Transmission, Leonida, HSM, PM, web-file-mgr are identified (the process name from S1 adds +1 to the signature).

## Before the test (once) — old copies
- [ ] Builds before fix-shortcut-lock are named `payload.elf` in the process list and cannot be safely told apart from other
      people's payloads (in the 12.60 report there were 5 of them, three in STOP state). **Restart the console** (or stop these
      `payload.elf` via Payload Manager's process manager), then load the needed payloads and our ELF again.
- [ ] In Payload Manager → "Active Processes" our process is called `ps5-dash.elf` (probe — `ps5-dash-probe.elf`).

## Single-instance (one instance, same port)
- [ ] Load `ps5-dash.elf` → notification `http://<IP>:10000/` (without "port busy, fallback").
- [ ] Load it once more → the notification again with **:10000**, the log shows `instance: ... port 10000 taken after N ms`;
      the process list has exactly one `ps5-dash.elf` (the old one finished, not hanging on 10001+).
- [ ] Load `ps5-dash-probe.elf` over `ps5-dash.elf` and vice versa — each time one copy, port 10000.
- [ ] Ports 10001–10009 are closed (`http://<IP>:10001/` does not respond).
- [ ] (optional) Occupy 10000 with someone else's service → ours moves to 10001 and notifies; free 10000 → within ~3 s
      the log shows `instance: base port 10000 is free again`, the notification "moved to …:10000", the shortcut is rewritten to 10000.

## Home-screen shortcut (DASH10000)
- [ ] After loading, the log has `shortcut: AppInstallAll (no TitleDir on this firmware) -> 0x00000000` and
      `shortcut: DASH10000 registered, deeplink http://<IP>:10000/`. Registration may take up to ~40 s (AppInstallAll
      re-registers all /user/app folders) — the system and HTTP must not hang.
- [ ] The "PS5 Dash" icon (temporary) appeared on the home screen. The icons of other apps (Leonida, Transmission,
      HSM…) are in place.
- [ ] The icon opens the panel (deeplink `http://<IP>:<port>/`, NOT 127.0.0.1). In Settings "Home-screen icon:
      installed — http://<IP>:10000/".
- [ ] probe: S6 create → PASS (`method: install_all`, `install_rc: 0`, `deeplink_ip` = the interface IP); S6 open → PASS
      (the panel opens from code); S6 remove → PASS, the icon disappeared. Then go through the missing S3/S4/S5 from the console
      (page opened via the shortcut) and "Download report" again.
- [ ] Reloading the ELF: the log has **no** new registration (idempotency, state "installed (up to date)").
- [ ] An IP change (another network/DHCP) or a port change → param.json is rewritten and registered again.
- [ ] The "Reinstall" button — registers again, without errors. If there is an error — the `install 0x…` text in Settings + the log.
- [ ] If the system "hung" while creating the shortcut — report it (state `timeout`, `hung: true`; HTTP must respond).

## Scanning (quick)
- [ ] Start the known services (ftpsrv 2121, Payload Manager 8084, klogsrv 3232, Transmission/others from the stores).
- [ ] Within ≤60 s (or with the "Scan" button) they appeared as tiles with the "NEW" label; name from the signature.
- [ ] The "Scan" button spins its icon, at the end a toast "New services found: N" (if there were new ones). Quick scan ≤3 s (the log has `quick scan … ms`).
- [ ] **elfldr did not get garbage**: after scans elfldr (9020/9021) works as before, no "broken ELF"/crashes.
      Ports 9020/9021/3232/9081/9090/47991 are only connected to (the log has no HTTP probes to them).
- [ ] Stop a service → its tile goes offline after ~5–10 s; one that is not pinned and not seen for 24 h goes to "Inactive".
- [ ] FTP tile: link `ftp://<IP>:2121/` (it will not open on the console — expected; from a PC/phone — with a client).

## Pinning and "Unknown service"
- [ ] Settings → "Show unknown services: Yes" → "Unknown service :port" tiles appear (dashed). "No" — hidden.
- [ ] Edit mode (pencil) → tap a discovered tile → "Pinned". The tile stays after a restart and when offline.
- [ ] Tile menu (context/F2): for a discovered one — "Pin" instead of "Edit/Delete".

## Full scan (on button)
- [ ] Settings → "Discovery" → "Full scan" → confirmation → progress "Full scan N% · found M" in Settings and on the button.
- [ ] Duration ≤60 s, the console/games do not noticeably slow down, the HTTP panel responds during the scan.
- [ ] A service on a non-standard port is found (as "Unknown" or by the signature's title/Server).

## Level A'
- Rejected in practice (S2 FAIL on 12.60), the `discovery-filedesc` option was removed; `scan.filedesc` is always `off`. Nothing to check.

## Phone
- [ ] From the phone at `http://<IP>:10000/` everything is the same: tiles, scan, pinning; links lead to the console IP.

## fix-shortcut-2: single instance on 12.60, probe without S7, PS5 key map
Before the test: restart the console once (copies stuck from earlier builds - `payload.elf` / `ps5-dash-probe.elf`
stat 4 - only go away with a restart).
1. Send `ps5-dash-probe.elf`, then `ps5-dash.elf` (no restart in between). Expected: the second takes port 10000
   (notification without "fallback"); in the process list (Payload Manager / S1) only `ps5-dash.elf` is left.
   Send `ps5-dash.elf` again: same port, still one copy.
2. Log `/data/ps5-dash/log/ps5-dash.log` - lines to look for:
   `shutdown request to port 10000 -> 202`, `port 10000 free N ms after the shutdown request` (normal path),
   `peer pid N before/500 ms after/2 s after SIGKILL: gone | still present, ppid P stat S ...`.
   If a line says `still there STOPPED after SIGKILL` - that copy has a thread stuck in a system call; it stays until a
   restart, the new copy uses a fallback port and moves back to 10000 when it frees.
3. Port held by something that is not a named copy (old build as `payload.elf`): it is NOT killed; notification
   "port 10000 busy (old copy, e.g. payload.elf?) - restart the console", notice on the page; back to 10000 later.
4. Probe: S7 is gone, "Run all" does not bring the payload down. S4: on "✕ Cross" press Cross - the row shows
   PASS "click on BUTTON" (Cross sends no key, only a click).
5. Dashboard with the controller: ✕ opens a tile; □ (F2) tile menu -> Move, D-pad, ✕ finishes the move (does not open
   the tile); ○ back; Options (F3) is left to the browser (ux3); L1/R1 jump between tile groups.
Send: the log file (or GET /api/v1/diag) and a photo/list of the processes if two copies are left.

## fix-nav-config (after 189170e): navigation, config, scanner
- [ ] ○ on the home page with no open windows: the browser goes back / closes, as in other apps.
- [ ] ○ closes in order: dialog/menu → "Move" mode → edit mode → settings page; after
      that the next ○ goes to the browser again. Opening/closing settings adds no "back" steps.
- [ ] Arrows to a tile, ✕ — exactly the highlighted tile opens (the browser cursor may be anywhere).
      The same in the tile menu, dialogs, file selection, sliders (− / + buttons).
- [ ] The browser cursor (if moved with the stick) — the click goes where the cursor is; an arrow turns focus mode on again.
- [ ] Pin a discovered unknown TCP service (e.g. :9050): the tile appears, after a payload restart
      all pinned tiles are in place. An old broken config.json (a tile without url) on load:
      the bad tile is dropped/repaired, the others stay, `config.json.broken` is next to it, a notification in the UI.
- [ ] The log has no `unk:10000…10009` and `unk:41800/51413`; another live copy of ps5-dash is visible as
      "ps5-dash (other copy)" only when showing unknown services is on.
- [ ] Quick scan in the log `discovery: quick scan ... ms` — no more than ~3000 ms.
- [ ] After a Wi-Fi drop the log has `discovery: no network ..., quick scan skipped` (instead of scanning loopback);
      after the network returns — `netif: <IP>`, the shortcut and links are back on the IP.
