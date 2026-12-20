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
