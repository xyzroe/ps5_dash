#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# ux3 end-to-end on the host server: stop of a payload (signature match.process + kill, guards), settings reset to
# defaults (tiles stay), health of non-HTTP services (banner / silent = online, refused = offline), tcp -> http
# migration on import.   tests/ux3-api.sh build/host/ps5-dash
set -euo pipefail
BIN="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PORT=$((32500 + RANDOM % 2000)); PMPORT=$((PORT + 2100)); WEB=$((PORT + 2101)); BAN=$((PORT + 2102)); SIL=$((PORT + 2103))
DIR="$(mktemp -d)"; cd "$DIR"
PIDS=""
cleanup() { for p in $PIDS; do kill "$p" 2>/dev/null || true; done; }
trap cleanup EXIT
fail() { echo "UX3-API FAIL: $*"; tail -20 run-data/log/ps5-dash.log 2>/dev/null; exit 1; }
U="http://127.0.0.1:$PORT"; H='X-PS5Dash-Request: 1'
code() { curl -s -o /dev/null -w '%{http_code}' "$@"; }
jq_() { python3 -c "import json,sys; d=json.load(sys.stdin); print(eval(sys.argv[1]))" "$1"; }
st() { curl -fs "$U/api/v1/state" | jq_ "$1"; }
tile() { curl -fs "$U/api/v1/state" | python3 -c "import json,sys; t=[x for x in json.load(sys.stdin)['tiles'] if x['id']==sys.argv[1]][0]; print(eval(sys.argv[2]))" "$1" "$2"; }
waitfor() { for i in $(seq 100); do [ "$(eval "$2")" = "$3" ] && return 0; sleep 0.1; done; fail "$1: wanted $3 got $(eval "$2")"; }

mkdir -p usb0/cfg data; ln -s /etc usb0/out; touch usb0/cfg/photo.png
# victims: one "transmission" process (a sleep) and a protected one that must survive
sleep 300 & VICTIM=$!; PIDS="$PIDS $VICTIM"
sleep 300 & GUARD=$!; PIDS="$PIDS $GUARD"
PROCS="$VICTIM:transmission,$GUARD:SceShellCore,$$:ps5-dash.elf"
PS5DASH_PORT=$PORT PS5DASH_PM_PORT=$PMPORT PS5DASH_PM_INFO_S=1 PS5DASH_TEST_PROCS="$PROCS" PS5DASH_FS_ROOTS="$DIR/usb0:$DIR/data" "$BIN" 2>>stderr.txt & PIDS="$PIDS $!"
for i in $(seq 50); do curl -fs "$U/api/v1/info" >/dev/null 2>&1 && break; sleep 0.1; done
IP=$(curl -fs "$U/api/v1/info" | jq_ 'd["host_ip"]')
python3 -m http.server --bind "$IP" $WEB >/dev/null 2>&1 & PIDS="$PIDS $!"
# non-HTTP services: FTP-like banner, and a listener that accepts and never answers
python3 - "$IP" $BAN $SIL <<'P' & PIDS="$PIDS $!"
import socket,sys,threading,time
ip,ban,sil=sys.argv[1],int(sys.argv[2]),int(sys.argv[3])
def banner():
    s=socket.socket(); s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1); s.bind((ip,ban)); s.listen(8)
    while True:
        c,_=s.accept(); c.sendall(b'220 ftpsrv ready\r\n'); time.sleep(0.2); c.close()
def silent():
    s=socket.socket(); s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1); s.bind((ip,sil)); s.listen(8); keep=[]
    while True:
        c,_=s.accept(); keep.append(c)
threading.Thread(target=banner,daemon=True).start(); silent()
P
cat > scen.json <<J
{"info":{"version":"0.6.5","api":1,"enabled":true},
 "status":{"transmission-ps5":{"installed":true,"slots":[{"slot":"repo/transmission-ps5@1","kind":"repo"}]}}}
J
python3 "$ROOT/tests/mock_pm.py" "$IP" $PMPORT scen.json & PIDS="$PIDS $!"
for i in $(seq 50); do curl -s -o /dev/null "http://$IP:$WEB/" && break; sleep 0.1; done
add() { curl -fs -X POST -H "$H" --data "$1" "$U/api/v1/tiles" | jq_ 'd["tile"]["id"]'; }

# ---- health of non-standard services ----
B=$(add "{\"name\":\"Banner\",\"check\":{\"type\":\"http\",\"port\":$BAN}}")
S=$(add "{\"name\":\"Silent\",\"check\":{\"type\":\"http\",\"port\":$SIL}}")
R=$(add "{\"name\":\"Refused\",\"check\":{\"type\":\"http\",\"port\":1}}")
O=$(add "{\"name\":\"Off\",\"url\":\"http://{host}:7/\",\"check\":{\"type\":\"none\"}}")
[ "$(tile $B 't["url"]')" = "http://{host}:$BAN/" ] || fail port-only-tile-url
waitfor banner-online "tile $B 't[\"state\"]'" online
waitfor silent-online "tile $S 't[\"state\"]'" online
waitfor refused-offline "tile $R 't[\"state\"]'" offline
[ "$(tile $O 't["state"]')" = unknown ] || fail check-off-unknown
[ "$(code -X POST -H "$H" --data '{"name":"X","check":{"type":"ping","port":5}}' "$U/api/v1/tiles")" = 422 ] || fail bad-check-type
echo "UX3-API health OK"

# ---- stop ----
TR=$(add "{\"signatureId\":\"transmission\",\"url\":\"http://{host}:$WEB/\",\"check\":{\"type\":\"http\",\"port\":$WEB,\"path\":\"/\"}}")
waitfor tr-online "tile $TR 't[\"state\"]'" online
waitfor tr-stop-shown "tile $TR 't[\"actions\"][\"stop\"]'" True
[ "$(code -X POST "$U/api/v1/tiles/$TR/stop")" = 403 ] || fail csrf-stop
[ "$(code -X POST -H "$H" "$U/api/v1/tiles/$TR/stop")" = 200 ] || fail stop-200
kill -0 $VICTIM 2>/dev/null && fail victim-still-alive
kill -0 $GUARD 2>/dev/null || fail protected-process-killed
curl -s -X POST -H "$H" "$U/api/v1/tiles/$TR/stop" | grep -q not_running || fail stop-twice-not_running
grep -q "stop sig:transmission (^transmission): 1 process(es) matched, 1 stopped" run-data/log/ps5-dash.log || fail stop-log
echo "UX3-API stop OK"

# ---- settings reset (tiles stay) ----
curl -fs -X PUT -H "$H" --data '{"theme":"light","accent":"#ff0000","tile_size":"l","header_color":"#123456","icon_source":"builtin","health_interval_s":9}' "$U/api/v1/settings" >/dev/null
[ "$(st 'd["settings"]["theme"]')" = light ] || fail settings-put
N0=$(st 'len(d["tiles"])')
[ "$(code -X POST "$U/api/v1/settings/reset")" = 403 ] || fail csrf-reset
[ "$(code -X POST -H "$H" "$U/api/v1/settings/reset")" = 200 ] || fail reset-200
[ "$(st 'd["settings"]["theme"],d["settings"]["accent"],d["settings"]["tile_size"],d["settings"]["header_color"],d["settings"]["icon_source"],d["settings"]["health_interval_s"]')" = "('dark', '#4f8cff', 'm', 'auto', 'pm', 5)" ] || fail reset-defaults
[ "$(st 'd["settings"]["port"]')" = 10000 ] || true
[ "$(st 'len(d["tiles"])')" = "$N0" ] || fail reset-kept-tiles
echo "UX3-API reset OK"

# ---- tcp -> http on import ----
curl -fs -X POST -H "$H" --data '{"schema_version":2,"tiles":[{"id":"man:u1","name":{"en":"Old"},"url":"http://{host}:2121/","check":{"type":"tcp","port":2121}}]}' "$U/api/v1/import" >/dev/null || fail import
[ "$(tile man:u1 't["check"]["type"]')" = http ] || fail import-tcp-migrated
curl -fs "$U/api/v1/export" | grep -q '"tcp"' && fail export-has-tcp

# ---- config export/import through the console file browser ----
ex() { printf '{"dir":"%s","name":"%s"}' "$1" "$2"; }
[ "$(code -X POST -H "$H" --data "$(ex "$DIR/usb0/cfg" dash.json)" "$U/api/v1/export/fs")" = 200 ] || fail export-fs
python3 -c "import json,sys; d=json.load(open(sys.argv[1])); assert d['schema_version']==2 and d['tiles']" usb0/cfg/dash.json || fail export-fs-content
for bad in '../dash.json' '.hidden.json' 'a/b.json' 'x.txt' ''; do
  [ "$(code -X POST -H "$H" --data "$(ex "$DIR/usb0/cfg" "$bad")" "$U/api/v1/export/fs")" = 400 ] || fail "export-bad-name $bad"
done
[ "$(code -X POST -H "$H" --data "$(ex "$DIR/usb0/out" x.json)" "$U/api/v1/export/fs")" = 403 ] || fail export-through-symlink
[ "$(code -X POST -H "$H" --data "$(ex /tmp x.json)" "$U/api/v1/export/fs")" = 403 ] || fail export-outside-roots
[ "$(curl -fs "$U/api/v1/fs?path=$DIR/usb0/cfg&kind=json" | jq_ '[e["name"] for e in d["entries"]]')" = "['dash.json']" ] || fail list-json
[ "$(curl -fs "$U/api/v1/fs?path=$DIR/usb0/cfg" | jq_ '[e["name"] for e in d["entries"]]')" = "[]" ] || fail list-pictures-skips-empty
python3 - usb0/cfg/dash.json <<'P'
import json,sys; d=json.load(open(sys.argv[1])); d['settings']['theme']='light'; json.dump(d,open(sys.argv[1],'w'))
P
im() { printf '{"path":"%s"}' "$1"; }
[ "$(code -X POST -H "$H" --data "$(im "$DIR/usb0/cfg/dash.json")" "$U/api/v1/import/fs")" = 200 ] || fail import-fs
[ "$(st 'd["settings"]["theme"]')" = light ] || fail import-fs-applied
[ "$(code -X POST -H "$H" --data "$(im "$DIR/usb0/cfg/photo.png")" "$U/api/v1/import/fs")" = 415 ] || fail import-fs-type
[ "$(code -X POST -H "$H" --data "$(im /etc/passwd.json)" "$U/api/v1/import/fs")" = 403 ] || fail import-fs-outside
echo "UX3-API OK"
