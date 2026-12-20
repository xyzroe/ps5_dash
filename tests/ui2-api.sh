#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# End-to-end test of ui-fixes-2 on the host server: config schema 1 with a removed built-in photo is migrated to the
# default pattern; the server-side file picker (roots, listing, hidden/foreign files, symlinks out of the root,
# traversal, wrong types, size limit, preview, import); pattern scale and header colour via settings/export/import.
#   tests/ui2-api.sh build/host/ps5-dash
set -euo pipefail
BIN="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
PORT=$((32500 + RANDOM % 2000))
DIR="$(mktemp -d)"; cd "$DIR"; DIR="$(pwd -P)"
PIDS=""
cleanup() { for p in $PIDS; do kill "$p" 2>/dev/null || true; done; rm -rf "$DIR"; }
trap cleanup EXIT
fail() { echo "UI2-API FAIL: $*"; tail -20 run-data/log/ps5-dash.log 2>/dev/null; exit 1; }
U="http://127.0.0.1:$PORT"; H='X-PS5Dash-Request: 1'
code() { curl -s -o out.bin -w '%{http_code}' "$@"; }
jq_() { python3 -c "import json,sys; d=json.load(sys.stdin); print(eval(sys.argv[1]))" "$1"; }
st() { curl -fs "$U/api/v1/state" | jq_ "$1"; }
enc() { python3 -c "import sys,urllib.parse; print(urllib.parse.quote(sys.argv[1], safe=''))" "$1"; }

# disks: usb0 with pictures, a secret dir outside the roots
mkdir -p disk/usb0/Pics/sub disk/usb0/.hidden disk/secret run-data
python3 - <<'PY'
import struct, zlib
def png(w, h):
    raw = b''.join(b'\x00' + b'\x80\x40\x20' * w for _ in range(h))
    ch = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    return b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + ch(b'IDAT', zlib.compress(raw)) + ch(b'IEND', b'')
open('disk/usb0/Pics/blue.png', 'wb').write(png(8, 4))
open('disk/usb0/Pics/zz.PNG', 'wb').write(png(2, 2))
open('disk/secret/s.png', 'wb').write(png(2, 2))
open('disk/usb0/Pics/fake.jpg', 'w').write('not a picture')
open('disk/usb0/Pics/doc.txt', 'w').write('x')
open('disk/usb0/Pics/.h.png', 'wb').write(png(2, 2))
open('disk/usb0/Pics/big.jpg', 'wb').write(b'\xff\xd8\xff' + b'\0' * (4 * 1024 * 1024 + 10))
PY
ln -s "$DIR/disk/secret" disk/usb0/Pics/out
ln -s "$DIR/disk/secret/s.png" disk/usb0/Pics/outfile.png
cat > run-data/config.json <<'JS'
{"schema_version":1,"rev":4,"settings":{"theme":"dark","background":{"kind":"builtin","value":"bokeh","dim":0.3}}}
JS

PS5DASH_PORT=$PORT PS5DASH_FS_ROOTS="$DIR/disk/usb0:$DIR/disk/usb9" "$BIN" 2>>stderr.txt & PIDS="$PIDS $!"
for i in $(seq 50); do curl -fs "$U/api/v1/info" >/dev/null 2>&1 && break; sleep 0.1; done

# ---- migration ----
[ "$(st 'd["settings"]["background"]["kind"],d["settings"]["background"]["value"]')" = "('pattern', 'dots')" ] || fail migrate-builtin
[ "$(st 'd["settings"]["background"]["scale"],d["settings"]["header_color"]')" = "(100, 'auto')" ] || fail new-defaults

# ---- picker ----
[ "$(curl -fs "$U/api/v1/fs" | jq_ '[r["path"] for r in d["roots"]]')" = "['$DIR/disk/usb0']" ] || fail roots-existing-only
L=$(curl -fs "$U/api/v1/fs?path=$(enc "$DIR/disk/usb0/Pics")")
[ "$(echo "$L" | jq_ '[(e["name"],e.get("dir",False)) for e in d["entries"]]')" = "[('sub', True), ('big.jpg', False), ('blue.png', False), ('fake.jpg', False), ('zz.PNG', False)]" ] \
  || fail "listing: $L"
[ "$(echo "$L" | jq_ 'd["parent"]')" = "$DIR/disk/usb0" ] || fail parent
[ "$(curl -fs "$U/api/v1/fs?path=$(enc "$DIR/disk/usb0/")" | jq_ 'd["parent"]')" = "" ] || fail parent-at-root
[ "$(code "$U/api/v1/fs?path=$(enc "$DIR/disk/usb0/Pics/../../secret")")" = 400 ] || fail traversal
[ "$(code "$U/api/v1/fs?path=$(enc "$DIR/disk/usb0/Pics/out")")" = 403 ] || fail symlink-dir-outside
[ "$(code "$U/api/v1/fs?path=$(enc "$DIR/disk/secret")")" = 403 ] || fail outside
[ "$(code "$U/api/v1/fs?path=/etc")" = 403 ] || fail etc
[ "$(code "$U/api/v1/fs?path=relative")" = 400 ] || fail relative
[ "$(code "$U/api/v1/fs?path=$(enc "$DIR/disk/usb0/nope")")" = 404 ] || fail missing
# preview
[ "$(curl -s -o out.bin -w '%{http_code} %{content_type}' "$U/api/v1/fs/file?path=$(enc "$DIR/disk/usb0/Pics/blue.png")")" = "200 image/png" ] || fail preview
[ "$(code "$U/api/v1/fs/file?path=$(enc "$DIR/disk/usb0/Pics/outfile.png")")" = 403 ] || fail preview-symlink-outside
[ "$(code "$U/api/v1/fs/file?path=$(enc "$DIR/disk/usb0/Pics/doc.txt")")" = 415 ] || fail preview-type
# import
imp() { curl -s -o out.json -w '%{http_code}' -X POST -H "$H" -H 'Content-Type: application/json' --data "{\"path\":\"$1\"}" "$U/api/v1/background/import"; }
[ "$(imp "$DIR/disk/usb0/Pics/blue.png")" = 201 ] || fail "import $(cat out.json)"
[ "$(jq_ 'd["name"]' < out.json)" = b1.png ] || fail import-name
cmp -s run-data/backgrounds/b1.png disk/usb0/Pics/blue.png || fail import-content
[ "$(imp "$DIR/disk/usb0/Pics/fake.jpg")" = 415 ] || fail import-fake
[ "$(imp "$DIR/disk/usb0/Pics/big.jpg")" = 413 ] || fail import-big
[ "$(imp "$DIR/disk/usb0/Pics/doc.txt")" = 415 ] || fail import-txt
[ "$(imp "$DIR/disk/usb0/Pics/outfile.png")" = 403 ] || fail import-symlink-outside
[ "$(imp "$DIR/disk/usb0/Pics/../../secret/s.png")" = 400 ] || fail import-traversal
[ "$(imp "$DIR/disk/secret/s.png")" = 403 ] || fail import-outside
[ "$(curl -s -o /dev/null -w '%{http_code}' -X POST -H "$H" --data 'nope' "$U/api/v1/background/import")" = 400 ] || fail import-bad-body
[ "$(curl -s -o /dev/null -w '%{http_code}' -X POST --data "{\"path\":\"$DIR/disk/usb0/Pics/blue.png\"}" "$U/api/v1/background/import")" = 403 ] || fail import-needs-header
[ "$(st 'len(d["media"]["backgrounds"])')" = 1 ] || fail one-background
ls run-data/backgrounds | grep -qv '^b1.png$' && fail stray-files

# ---- scale + header colour: settings, export/import ----
curl -fs -X PUT -H "$H" --data '{"background":{"kind":"pattern","value":"hex","scale":250},"header_color":"#ffcc00"}' "$U/api/v1/settings" >/dev/null || fail put
[ "$(code -X PUT -H "$H" --data '{"background":{"scale":20}}' "$U/api/v1/settings")" = 422 ] || fail scale-range
[ "$(code -X PUT -H "$H" --data '{"header_color":"yellow"}' "$U/api/v1/settings")" = 422 ] || fail header-color-format
curl -fs "$U/api/v1/export" > exp.json
[ "$(jq_ 'd["schema_version"]' < exp.json)" = 2 ] || fail export-schema
curl -fs -X PUT -H "$H" --data '{"background":{"scale":100},"header_color":"auto"}' "$U/api/v1/settings" >/dev/null
curl -fs -X POST -H "$H" -H 'Content-Type: application/json' --data-binary @exp.json "$U/api/v1/import" >/dev/null || fail import-config
[ "$(st 'd["settings"]["background"]["scale"],d["settings"]["header_color"]')" = "(250, '#ffcc00')" ] || fail roundtrip

# ---- credits checker refuses photos coming back ----
neg() { rm -rf cc; mkdir -p cc/tools; cp -R "$REPO/assets" cc/; cp "$REPO/CREDITS.md" cc/; cp "$REPO/tools/credits-check.py" cc/tools/; }
neg; python3 cc/tools/credits-check.py >/dev/null || fail credits-clean
neg; mkdir -p cc/assets/bg; printf '\xff\xd8\xff' > cc/assets/bg/x.jpg; echo '| `assets/bg/x.jpg` | a | CC0 |' >> cc/CREDITS.md
python3 cc/tools/credits-check.py >/dev/null && fail credits-photo-accepted
neg; echo 'see https://unsplash.com/photos/x' >> cc/CREDITS.md; python3 cc/tools/credits-check.py >/dev/null && fail credits-stale-accepted
neg; printf '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 4 4"></svg>' > cc/assets/patterns/nosize.svg
python3 cc/tools/credits-check.py >/dev/null && fail credits-pattern-size
echo "ui2-api OK"
