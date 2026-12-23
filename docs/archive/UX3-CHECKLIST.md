# ux3 — PS5 check (12.60)
Load `build/ps5-dash.elf` (and separately `build/ps5-dash-probe.elf` for item 0).
- [ ] 0. Probe → S4 "Touchpad: start", press the touchpad 1–2 times within 6 s; "Download report" → send it (`s4.touchpad.events`).
- [ ] 0. In the app Options/F3 opens only the browser menu; settings — with the "Settings" button in the header (D-pad).
- [ ] 1. "Edit": under each tile the buttons "Edit" / "Pin" / "Unpin"; nothing is drawn over the tile.
      A discovered tile: "Edit" → save → it is pinned with the changes. One pinned from a signature — a pin
      icon next to "NEW", without overlaps; "Unpin" returns it to the discovered ones.
- [ ] 2. Editor: the field "Link to a payload in Payload Manager" on all tiles; selection from the PM list (installed ones on top).
- [ ] 3. Settings → System → "Reset settings" (confirmation) — theme/colors/background/language to defaults, tiles stay.
      "Delete all tiles" (confirmation).
- [ ] 4. Editor: only port and HTTP path, check "HTTP / None". FTP (ftpsrv 2121) and other non-HTTP services — "online".
- [ ] 5. Tiles of payloads installed in PM show the PM icon (cache `/data/ps5-dash/cache/icons`).
      Settings → "Tile icons: Built-in" — glyphs; a tile can choose "Icon from Payload Manager".
- [ ] 6. Nowhere is there "Update"/versions/"Check for updates".
- [ ] 7. The settings page is full width (on the TV — two columns of cards), the safe area is respected.
- [ ] A. A running payload from PM with a known process (Transmission, web-file-mgr, homescreenmanager, elfldr…):
      the "Stop" button → confirmation (✕ — stop, ○ — cancel) → toast, the tile goes "offline",
      "Launch" appears. System processes and ps5-dash itself are not touched.
- [ ] B. Settings → Export "To console": choose /mnt/usb0 (or /data), file name → "Save here"; Import
      "From console": choose this .json. On the console there are no download/device-file buttons; on the phone — both exist.
      Icon/background "From console disk" — the same file picker.
- [ ] C. Footer on the home page and in settings: "ps5-dash <version> · © xyzroe · GPL-3.0-or-later · Source code · About",
      does not overlap the tiles.
