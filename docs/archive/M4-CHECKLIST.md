# M4 — manual owner check (PS5 12.60 + phone): Payload Manager and customization

ELF: `build/ps5-dash.elf` (branch ui-fixes-2 = main + UI fixes from the M4 test, see M4-NOTES.md; path and sha256 in the agent's report). Load as usual. Requires Payload Manager ≥ 0.6.5
(API level 1) on port 8084. Logs: `/data/ps5-dash/log/ps5-dash.log` (lines `pldmgr:` and `media:`).
Important: ps5-dash reaches PM via the **console's LAN IP** (`http://<IP>:8084`), not 127.0.0.1; links and host:port on
tiles also come from the LAN IP (`host_ip` in Settings → About / `GET /api/v1/info`).

## Payload Manager: buttons
Preparation: in PM install 2 payloads from the catalog (e.g. ftpsrv and another one with a service), one of them an old
version if possible (or any one for which PM shows "Update"). In ps5-dash add their tiles
(signatures with `pm_id`; for a manual tile — the "ID in Payload Manager" field in the editor).
- [ ] Settings → Payload Manager: "available, version …"; the log has `pldmgr: <IP>:8084 available`.
- [ ] An installed and **not running** payload: the tile has a "Launch" button. Press it (D-pad, Cross) — toast
      "Launching …", then "… launched"; the payload really starts; the button disappears and does not return once the tile
      is online.
- [ ] A **running** payload has no "Launch" button (neither on the tile nor in the Square/F2 menu).
- [ ] A payload not installed in PM: no buttons.
- ~~Updates via PM (version badge, "Update", "Check for updates")~~ — removed in ux3 (owner: not our
  task), see UX3-CHECKLIST.md and CLEANUP.md.
- [ ] If a payload has 2 copies (from two sources): "Launch" asks which copy.
- [ ] In PM's settings **turn the API off** → in ps5-dash Settings → "Check for updates" (or wait ≤ 10 min):
      the hint "Enable the API in Payload Manager settings…", buttons on tiles are hidden, the rest works.
      Turn the API on → "Check for updates" → the buttons are back.
- [ ] Unload/do not start PM: the hint "Payload Manager is not running on port 8084…", tiles work.
- [ ] From the phone the same buttons work (the request to PM is made by the console, not the phone).

## Appearance
- [ ] Theme: dark / light / auto; accent: palette and `#rrggbb` input (an invalid one — a toast with a hint).
- [ ] Tile size S/M/L on the TV and phone.
- [ ] Background: tabs only "Color", "Patterns", "My pictures" (there is no "Photos" tab). If a photo was selected earlier —
      after loading the ELF the background became the "dots" pattern.
- [ ] Background → "Patterns": 9 patterns, visible in the light theme too. "Pattern scale": focus on the bar, ←/→ arrows change
      50–300 % in steps of 10, the pattern changes immediately, focus does not leave; ✕ on "−"/"+" works too; ↑/↓ leave the slider;
      after a restart the scale is the same.
- [ ] Background → "Color": several colors + "as in the theme".
- [ ] Background → "My pictures" → "Choose on the console" (PS5): a list of drives (/data, /mnt/usb0… with a flash drive connected);
      ✕ opens a folder, "Up" — back; pictures show their size, files > 4 MB are marked "too large" and cannot be
      selected; with focus on a picture a preview on the right; ✕ on a picture — toast "Picture added", the background changed,
      the picture appeared in the list. ○ closes the window. Folders/files with a dot and non-pictures are not shown.
- [ ] From the phone "Upload picture" (JPEG/PNG up to 4 MB) still works; > 4 MB / not a picture — an error.
      Delete the current picture — the background returned to the color.
- [ ] Header → "Header text": "Auto" — on a light background color (e.g. a light swatch) the text is dark, on a dark one —
      white, on your own picture it is readable; swatches and `#rrggbb` input change the color of the title, status and header buttons
      immediately; the hint "Contrast … :1" and a warning at < 4.5:1; after a restart the color is kept.
- [ ] "Tile opacity" 40–100 %.
- [ ] The `/data/ps5-dash/bg/` directory from past builds is no longer needed (can be deleted via FTP); ELF ~0.5 MB.

## Tiles: icons, order, groups
- [ ] Tile editor → "Icon": built-in glyphs; "Upload icon" (PNG/SVG ≤ 256 KB) from the phone —
      the icon is visible on the tile; an SVG with a script is rejected ("SVG contains scripts…").
- [ ] PS5: Square/F2 on a tile → "Move": arrows move the tile (including between groups), Cross or
      Circle — "Order saved"; after a payload restart the order is the same.
- [ ] Phone: "Edit" → hold a tile for ~0.3 s and drag; the order is saved.
- [ ] Settings → Groups: add "Media", rename, move up, delete (tiles stay without a group).
      Tile menu → "Group…" → move to a group; on the home page the group's heading is above its tiles.

## System
- [ ] Export → change theme/background/order → Import the file: everything came back (theme, background, pattern scale, header color, blur, opacity,
      order, groups, tile icons).
- [ ] ru/en: all new labels are translated (no keys like `pm.xxx` on screen).

## M2 × M4 junction (after the merge)
- [ ] Header: the "Scan" button next to "Edit"; during a scan it spins, the "Launch" buttons on
      tiles do not disappear and do not jump.
- [ ] A discovered tile ("new" badge): menu → "Pin"; if its signature has `pm_id` and PM is available — "Launch"
      is there too. After pinning — the usual items (Move, Group…, Edit, Delete).
- [ ] Inactive discovered ones — a collapsed block "Inactive (N)" under the groups.
- [ ] Settings → About: "Console address" = the same IP as in the log `netif:` and `pldmgr: <IP>:8084`.
- [ ] Tile links and host:port open on the interface IP both from the console and from the phone.
- [ ] The home-screen shortcut (M2) is still there after loading this ELF; the known deeplink problem
      127.0.0.1 in platform_ps5.c is being fixed separately in the fix-shortcut-lock branch.

## fix-nav-config: Options and picture selection
- ~~Options (F3) opens settings~~ — replaced in ux3: Options/F3 belongs entirely to the browser, settings are opened
  with the "Settings" button in the header (see UX3-CHECKLIST.md).
- [ ] Settings → Background → "Own picture": on the console only the pick-from-disk button (server-side browser),
      on a phone/computer — both buttons (from the console disk and a file from the device).
- [ ] Tile editor → icon: on the console the "From console disk" button (PNG from USB) — the icon is added;
      on the phone there is also a file upload.
