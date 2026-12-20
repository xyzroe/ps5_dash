# M4 notes: fixes after the owner's console test (branch ui-fixes-2)

## 1. Built-in photos removed
Owner's decision after the M4 test. Removed: `assets/bg/*.jpg`, `assets/bg/backgrounds.json`, the photo credits,
`BG_EMBED`, the first-run copy to `/data/ps5-dash/bg/`, `/bg/b/*`, `state.media.photos`, the "Photos" tab.
Left: built-in SVG patterns, "My pictures" (upload or console picker), colour / theme default.
ELF: ~1.6 MB → **483 KB** (`build/ps5-dash.elf`). Config migration: schema 1 → 2; a background of kind
`builtin` (also from imports and old cached UIs) becomes the default pattern `dots` (`CFG_DEFAULT_PATTERN`).
`/data/ps5-dash/bg/` from M4 builds is no longer read; the owner may delete it.
`tools/credits-check.py` now fails on any raster file under `assets/bg|patterns` and on stale photo credits.

## 2. Choosing an own picture on the console
The PS5 browser does not open `<input type=file>` (the owner checked). How other projects handle this:

| Project | Approach |
|---|---|
| Transmission-PS5 (`patches/web-client/js/ps5-files.js`, `src/daemon/fs_picker.cc`) | **Server-side picker**: read-only RPC `ps5_files` lists the disks (`/data`, `/mnt/usbN`, `/mnt/extN`) and folders; the chosen `.torrent` is opened by path on the server. The file input stays for computers only. |
| PS5HomeScreenManager (`web/index.html`) | Only `<input type=file>`: meant for a phone/PC; on the console it does not work. |
| ps5-payload-manager (`StorageHub.jsx`) | Lists payloads already on the disks (`/data`, `/mnt/usb*`) on the server; no browser upload on the console. |
| leonida-enhanced-edition webui | No file picking; settings only. |

**Chosen: server-side picker** (same idea as Transmission-PS5, which works on 12.60). `src/core/fspick.c`:
`GET /api/v1/fs` (roots), `GET /api/v1/fs?path=` (folders + `*.jpg|jpeg|png`), `GET /api/v1/fs/file?path=`
(preview), `POST /api/v1/background/import {"path"}` (copy to `/data/ps5-dash/backgrounds/b<N>`).
Safety: only absolute paths below a whitelisted root (`/data`, `/mnt/usb0–7`, `/mnt/ext0–7`); no `.`/`..`
components, `//`, control characters or backslashes; `realpath()` of the target must stay below the root's
realpath (symlinks leading out are hidden in listings and refused); hidden names are not listed; ≤ 400 entries;
type checked by content (magic bytes) with the same 4 MB / 8192 px limits as uploads; import needs the CSRF
header like every mutation. Read-only apart from the copy.
UI (`web/src/picker.ts`): a dialog with rows as real `<button>`s (on PS5 Cross produces only a native click), Up row,
size next to each picture, too-large ones marked; the focused picture gets a preview on the right (one image at
a time, not a grid of thumbnails: full-size JPEGs from a USB stick would be too heavy for the console browser).
Circle/Escape closes it. Upload from a phone/PC (`<input type=file>`) stays next to the button.
**Import by URL: not done** — https needs TLS in the server (none in the payload), plain http would let the page
make the console fetch arbitrary LAN addresses (SSRF); the disk picker covers the need.

## 3. Pattern scale
`settings.background.scale`, 50–300 %, default 100 (C validation, schema, export/import). The UI scales the
pattern's intrinsic size (`state.media.patterns[].w/h`, read from the SVG by `tools/embed_media.py`) via
`background-size`. Control: own slider — the focused track takes Left/Right (own keydown handler, stops the
event before the document-level navigation), − / + buttons for Cross; applied live, saved once per pause (400 ms).

## 4. Header text colour
`settings.header_color`: `auto` (default) or `#rrggbb`. Auto = white `#ffffff` or dark `#111418`, whichever has
the higher WCAG 2.x contrast against the effective background: the colour, the theme background for
patterns/theme default, or for an own picture the average of its top quarter (canvas, cached) darkened by the
dim overlay. Applies to the title, status/summary and header buttons (their background becomes translucent dark or
light to match). Settings card "Header text": Auto, 8 swatches, hex input, contrast ratio hint with a warning
below 4.5:1. Unit tests check AA contrast on the light and dark preset colours.

## 5. Circle, Options and Cross on the PS5 browser (fix3, after the 189170e test)
- **Circle / Escape** is handled by the page only when there is something to close: a dialog (top of the stack),
  move mode, edit mode, the settings page. Then `preventDefault`. With nothing open the event is left untouched,
  so the browser goes back in its history and on the last step closes itself, as in every other PS5 app.
- **No history entries**: home/settings are an in-memory page switch (`app.go`), the header buttons are
  `<button>`s, not `#/settings` links. A `#/settings` in the URL is still read once as a deep link and dropped with
  `history.replaceState` (adds no entry). Dialogs, pickers and move mode never touch the history.
- **Options (F3)** toggles our settings: closed -> open, open -> closed, both `preventDefault`. With a dialog open
  F3 is not ours (no `preventDefault`), so the browser's own Options menu is never blocked for good.
  If the browser opens its menu on Options anyway, our handler still only toggles the page: no stuck state.
- **Cross in cursor mode**: the browser turns Cross into a native click at its (hidden) cursor, which after
  D-pad navigation may sit over any element (probe S4: `click.target = BODY`). Input mode: any mapped key
  (arrows, Enter, Escape, F-keys) -> `pad`; a real pointer movement (>= 6 px between mousemove events; the
  synthetic mousemove after scrolling repeats the same coordinates and is ignored) or a touch -> `pointer`.
  In `pad` mode a capture-phase `mousedown` outside the focused element is cancelled (the focus stays) and a
  native `click` (detail >= 1) outside it is cancelled and replaced by `.click()` on `document.activeElement`.
  `element.click()` and keyboard activation have detail 0 and are never redirected, so nothing fires twice.
  Move mode still takes Cross first (as "ok").
- **Image files on the console**: the native file input does not work there (probe `file_dialog=false`): on a
  console (UA contains `PlayStation`) only the server-side disk picker is shown, for backgrounds and now also for
  own icons (`POST /api/v1/icons/import`, PNG); a computer or phone gets both buttons.
