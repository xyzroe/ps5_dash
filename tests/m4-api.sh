#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# End-to-end test of M4 on the host server: Payload Manager client against tests/mock_pm.py (listening on the
# interface IP, not loopback) with every PM error code, slow launch with SSE progress, catalog + icons, stop guards,
# API off, PM down; no update/refresh endpoints any more (ux3); uploads
# (limits, wrong types, unsafe SVG, path traversal), built-in patterns, export/import of the new settings.
#   tests/m4-api.sh build/host/ps5-dash
set -euo pipefail
BIN="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PORT=$((29000 + RANDOM % 3000)); PMPORT=$((PORT + 300)); WEB=$((PORT + 301))
DIR="$(mktemp -d)"; cd "$DIR"
PIDS=""
cleanup() { for p in $PIDS; do kill "$p" 2>/dev/null || true; done; }
trap cleanup EXIT
fail() { echo "M4-API FAIL: $*"; tail -20 run-data/log/ps5-dash.log 2>/dev/null; exit 1; }
U="http://127.0.0.1:$PORT"; H='X-PS5Dash-Request: 1'
code() { curl -s -o /dev/null -w '%{http_code}' "$@"; }
jq_() { python3 -c "import json,sys; d=json.load(sys.stdin); print(eval(sys.argv[1]))" "$1"; }
st() { curl -fs "$U/api/v1/state" | jq_ "$1"; }
tile() { curl -fs "$U/api/v1/state" | python3 -c "import json,sys; t=[x for x in json.load(sys.stdin)['tiles'] if x['id']==sys.argv[1]][0]; print(eval(sys.argv[2]))" "$1" "$2"; }
waitfor() { for i in $(seq 100); do [ "$(eval "$2")" = "$3" ] && return 0; sleep 0.1; done; fail "$1: wanted $3 got $(eval "$2")"; }
scen() { cat > scen.json; }

PS5DASH_PORT=$PORT PS5DASH_PM_PORT=$PMPORT PS5DASH_PM_INFO_S=1 "$BIN" 2>>stderr.txt & PIDS="$PIDS $!"
for i in $(seq 50); do curl -fs "$U/api/v1/info" >/dev/null 2>&1 && break; sleep 0.1; done
IP=$(curl -fs "$U/api/v1/info" | jq_ 'd["host_ip"]')
[ -n "$IP" ] && [ "$IP" != "127.0.0.1" ] || echo "note: no LAN interface, mock on $IP"
curl -sN "$U/api/v1/events" > ev.txt & PIDS="$PIDS $!"
python3 -m http.server --bind "$IP" $WEB >/dev/null 2>&1 & PIDS="$PIDS $!"
for i in $(seq 50); do curl -fs "http://$IP:$WEB/" >/dev/null 2>&1 && break; sleep 0.1; done

# ---- PM absent ----
waitfor pm-checked "st 'd[\"pldmgr\"][\"checked\"]'" True
[ "$(st 'd["pldmgr"]["error"]')" = pm_unavailable ] || fail pm-unavailable-state
add() { curl -fs -X POST -H "$H" --data "$1" "$U/api/v1/tiles" | jq_ 'd["tile"]["id"]'; }
FTP=$(add '{"signatureId":"ftpsrv","check":{"type":"tcp","port":1}}')
[ "$(tile $FTP 't["check"]["type"]')" = http ] || fail tcp-migrated-to-http
RUN=$(add "{\"name\":\"Runner\",\"url\":\"http://{host}:$WEB/\",\"pm_id\":\"runner\",\"check\":{\"type\":\"http\",\"port\":$WEB,\"path\":\"/\"}}")
T2=$(add '{"name":"Tool2","url":"http://{host}:2/","pm_id":"tool2","check":{"type":"http","port":2}}')
AMB=$(add '{"name":"Amb","url":"http://{host}:3/","pm_id":"amb","check":{"type":"http","port":3}}')
NI=$(add '{"name":"NotInst","url":"http://{host}:4/","pm_id":"nope","check":{"type":"http","port":4}}')
# a signature tile with match.process (transmission) running on the mock web port
TR=$(add "{\"signatureId\":\"transmission\",\"url\":\"http://{host}:$WEB/\",\"check\":{\"type\":\"http\",\"port\":$WEB,\"path\":\"/\"}}")
[ "$(code -X POST -H "$H" "$U/api/v1/tiles/$FTP/launch")" = 503 ] || fail launch-503-no-pm
curl -s -X POST -H "$H" "$U/api/v1/tiles/$FTP/launch" | grep -q '"pm_unavailable"' || fail code-pm_unavailable
[ "$(code -X POST -H "$H" "$U/api/v1/tiles/$FTP/update")" = 404 ] || fail update-endpoint-gone
[ "$(code -X POST -H "$H" "$U/api/v1/pm/refresh")" = 404 ] || fail refresh-endpoint-gone

# ---- PM up ----
slot() { echo "{\"slot\":\"repo/$1@1a2b3c4d\",\"kind\":\"repo\",\"installed_version\":\"v1\",\"latest_version\":\"v2\",\"update_available\":true,\"updatable\":true}"; }
scen <<J
{"info":{"version":"0.6.5","api":1,"enabled":true},
 "status":{"ftpsrv":{"installed":true,"slots":[$(slot ftpsrv)]},
           "runner":{"installed":true,"slots":[$(slot runner)]},
           "tool2":{"installed":true,"slots":[$(slot tool2)]},
           "transmission-ps5":{"installed":true,"slots":[$(slot transmission-ps5)]},
           "amb":{"installed":true,"slots":[$(slot amb),$(slot amb | sed 's/@1a2b3c4d/@ffff0000/')]}},
 "catalog":{"sources":[{"id":"default","icons_revision":"r1","payloads":[
     {"id":"ftpsrv","name":"FTP server","icon_key":"kftp","source_id":"default"},
     {"id":"runner","name":"Runner","icon_key":"kbad","source_id":"default"},
     {"id":"other","name":"Other payload","source_id":"default"}]}]},
 "icons":{"default":{"kftp":"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAABAAAAAQCAIAAACQkWg2AAAAFklEQVR4nGNocFAgCTGMahjVMHw1AAB3KeABgv13MwAAAABJRU5ErkJggg==","kbad":"data:image/svg+xml;base64,PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIG9ubG9hZD0ieCgpIi8+"}},
 "delay":{"launch":3}}
J
python3 "$ROOT/tests/mock_pm.py" "$IP" $PMPORT scen.json pm.log & PIDS="$PIDS $!"
for i in $(seq 100); do curl -s -o /dev/null "http://$IP:$PMPORT/" && break; sleep 0.1; done   # listening (any status)
waitfor pm-available "st 'd[\"pldmgr\"][\"available\"]'" True
waitfor ftp-known "tile $FTP 't[\"pm\"][\"known\"]'" True
waitfor run-online "tile $RUN 't[\"state\"]'" online
[ "$(tile $FTP 't["actions"]["launch"]')" = True ] || fail ftp-launch-shown
[ "$(tile $FTP 't["actions"].get("update")')" = None ] || fail update-action-gone
curl -fs "$U/api/v1/state" | grep -q 'latest_version\|update_available\|updatable\|refreshing' && fail versions-in-state
[ "$(tile $RUN 't["actions"]["launch"]')" = False ] || fail running-launch-hidden
[ "$(tile $NI 't["actions"]["launch"]')" = False ] || fail not-installed-launch-hidden
# icons from PM: cached as PNG, served as /icon/pm/<key>.png; the unsafe SVG is refused
waitfor ftp-icon "tile $FTP 't[\"pm_icon\"]'" /icon/pm/kftp.png
[ "$(tile $RUN 't["pm_icon"]')" = None ] || fail unsafe-icon-refused
[ -f run-data/cache/icons/kftp.png ] || fail icon-cached-on-disk
icon_head=$(curl -fs "$U/icon/pm/kftp.png" | od -An -c -N4 || true)  # no early-closing pipe: SIGPIPE + pipefail made this flaky
case "$icon_head" in *P*N*G*) ;; *) fail icon-served ;; esac
[ "$(code "$U/icon/pm/..%2Fconfig.json")" = 404 ] && [ "$(code "$U/icon/pm/x.exe")" = 404 ] || fail icon-path-guard
# catalog for the binding picker
[ "$(curl -fs "$U/api/v1/pm/catalog" | jq_ '[p["id"] for p in d["payloads"]]')" = "['ftpsrv', 'runner', 'other']" ] || fail catalog
[ "$(curl -fs "$U/api/v1/pm/catalog" | jq_ '[p["installed"] for p in d["payloads"]]')" = "[True, True, False]" ] || fail catalog-installed
python3 - "$IP" $PMPORT <<'P' || fail pm-request-headers
import json,sys
ip,port=sys.argv[1],sys.argv[2]
L=[json.loads(l) for l in open('pm.log')]
assert L, 'no requests'
for r in L:
    assert r['host']==f'{ip}:{port}', r
    assert r['origin'] is None, r
assert all(r['client']==ip for r in L) or ip=='127.0.0.1', L[0]
assert any(r['path']=='/repository_payloads' for r in L) and any(r['path'].startswith('/repository_icons?source=default') for r in L)
P

# ---- stop (sysctl + kill by the signature's match.process; host: PS5DASH_TEST_PROCS) ----
waitfor tr-online "tile $TR 't[\"state\"]'" online
[ "$(tile $TR 't["actions"]["stop"]')" = True ] || fail stop-shown
[ "$(tile $RUN 't["actions"]["stop"]')" = False ] || fail stop-hidden-without-signature-process
[ "$(tile $FTP 't["actions"]["stop"]')" = False ] || fail stop-hidden-offline
[ "$(code -X POST "$U/api/v1/tiles/$TR/stop")" = 403 ] || fail csrf-stop
curl -s -X POST -H "$H" "$U/api/v1/tiles/$TR/stop" | grep -q stop_unavailable || fail stop-unavailable-without-proclist
curl -s -X POST -H "$H" "$U/api/v1/tiles/$RUN/stop" | grep -q not_stoppable || fail code-not_stoppable
echo "M4-API PM OK (stop flow: tests/ux3-api.sh)"

# ---- launch ----
[ "$(code -X POST "$U/api/v1/tiles/$FTP/launch")" = 403 ] || fail csrf-launch
[ "$(code -X POST -H "$H" "$U/api/v1/tiles/$RUN/launch")" = 409 ] || fail launch-running-409
curl -s -X POST -H "$H" "$U/api/v1/tiles/$RUN/launch" | grep -q already_running || fail code-already_running
curl -s -X POST -H "$H" "$U/api/v1/tiles/$NI/launch" | grep -q not_installed || fail code-not_installed
curl -s -X POST -H "$H" "$U/api/v1/tiles/$AMB/launch" | grep -q ambiguous_slot || fail code-ambiguous
[ "$(code -X POST -H "$H" "$U/api/v1/tiles/$AMB/launch?slot=repo%2Fx%40y")" = 400 ] || fail bad-slot
[ "$(code -X POST -H "$H" "$U/api/v1/tiles/$AMB/launch?slot=repo%2Famb%40ffff0000")" = 202 ] || fail slot-launch
[ "$(code -X POST -H "$H" "$U/api/v1/tiles/$FTP/launch")" = 202 ] || fail launch-202
[ "$(code -X POST -H "$H" "$U/api/v1/tiles/$FTP/launch")" = 409 ] || fail launch-busy
T0=$(python3 -c 'import time;print(time.time())')
SC=$(code "$U/api/v1/state"); [ "$SC" = 200 ] || fail "state-during-launch $SC"
python3 -c "import time,sys; sys.exit(time.time()-$T0>1)" || fail server-blocked-by-launch
[ "$(tile $FTP 't["pm"]["task"]')" = launch ] || fail task-in-state
waitfor launch-done "grep -c '\"tile\":\"$FTP\",\"pm_id\":\"ftpsrv\",\"action\":\"launch\",\"status\":\"done\"' ev.txt" 1
grep '"action":"launch","status":"running"' ev.txt | grep -q '"elapsed_s":2' || fail launch-progress
[ "$(tile $FTP 't["actions"]["launch"]')" = False ] || fail launch-hidden-after-launch
sed -i.b 's/"delay":{"launch":3}/"delay":{"launch":0}/' scen.json; rm -f scen.json.b

# every PM error code reaches the client as task code
for c in busy launch_failed not_in_catalog internal_error source_removed local_slot not_allowed bad_request forbidden not_installed; do
  sed -i.b "s/\"delay\"/\"fail\":{\"launch:tool2\":\"$c\"},\"delay\"/" scen.json
  [ "$(code -X POST -H "$H" "$U/api/v1/tiles/$T2/launch")" = 202 ] || fail "launch-$c-202"
  waitfor "err-$c" "grep -c '\"tile\":\"$T2\",\"pm_id\":\"tool2\",\"action\":\"launch\",\"status\":\"error\",\"elapsed_s\":[0-9]*,\"code\":\"$c\"' ev.txt" 1
  mv scen.json.b scen.json
done

# ---- API off / PM down (info is re-read every PS5DASH_PM_INFO_S) ----
sed -i.b 's/"enabled":true/"enabled":false/' scen.json
waitfor api-off "st 'd[\"pldmgr\"][\"error\"]'" pm_api_disabled
[ "$(code -X POST -H "$H" "$U/api/v1/tiles/$T2/launch")" = 503 ] || fail api-off-503
curl -s -X POST -H "$H" "$U/api/v1/tiles/$T2/launch" | grep -q pm_api_disabled || fail code-api-off
[ "$(tile $T2 't["actions"]["launch"]')" = False ] || fail api-off-buttons-hidden
mv scen.json.b scen.json
sed -i.b 's/"api":1/"api":0/' scen.json
waitfor pm-old "st 'd[\"pldmgr\"][\"error\"]'" pm_too_old
mv scen.json.b scen.json
sed -i.b 's/^{/{"down":true,/' scen.json
waitfor pm-down "st 'd[\"pldmgr\"][\"error\"]'" pm_unavailable


# ---- uploads ----
python3 - <<'P'
import struct,zlib
def png(w,h,extra=b''):
    raw=b''.join(b'\0'+b'\x80\x40\x20'*w for _ in range(h))
    ch=lambda t,d: struct.pack('>I',len(d))+t+d+struct.pack('>I',zlib.crc32(t+d))
    return b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+ch(b'tEXt',extra)+ch(b'IDAT',zlib.compress(raw))+ch(b'IEND',b'')
open('i.png','wb').write(png(64,64,b'c\0x'))
open('big.png','wb').write(png(64,64,b'c\0'+b'x'*(256*1024)))
open('trunc.png','wb').write(png(64,64)[:-12])
open('huge.png','wb').write(png(2000,1,b''))
open('ok.svg','w').write('<?xml version="1.0"?>\n<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 8 8"><defs><linearGradient id="g"/></defs><rect width="8" height="8" fill="url(#g)"/></svg>')
open('script.svg','w').write('<svg xmlns="http://www.w3.org/2000/svg"><script>alert(1)</script></svg>')
open('onload.svg','w').write('<svg xmlns="http://www.w3.org/2000/svg" onload="alert(1)"></svg>')
open('ext.svg','w').write('<svg xmlns="http://www.w3.org/2000/svg"><image href="http://evil/x.png"/></svg>')
open('bigbg.bin','wb').write(b'\xff\xd8\xff'+b'\0'*(4*1024*1024))
P
up() { curl -s -o out.json -w '%{http_code}' -X POST -H "$H" -H "Content-Type: $2" --data-binary "@$3" "$U/api/v1/$1"; }
[ "$(up icons image/png i.png)" = 201 ] || fail icon-png
grep -q '"icon":"upload:u1.png"' out.json || fail icon-name
[ "$(up icons image/svg+xml ok.svg)" = 201 ] || fail icon-svg
curl -fsI "$U/icon/u2.svg" | grep -qi "content-security-policy: default-src 'none'" || fail svg-csp
curl -fsI "$U/icon/u1.png" | grep -qi 'content-type: image/png' || fail icon-get
for f in script onload ext; do [ "$(up icons image/svg+xml $f.svg)" = 422 ] || fail "unsafe-svg-$f"; done
[ "$(up icons image/png big.png)" = 413 ] || fail icon-413
[ "$(up icons image/png huge.png)" = 422 ] || fail icon-dimensions
[ "$(up icons image/png trunc.png)" = 415 ] || fail icon-truncated
# a small JPEG (SOF0 1920x1080 header + filler; the built-in photos it used to take are gone)
python3 -c "import sys; open('photo.jpg','wb').write(bytes([0xff,0xd8,0xff,0xe0,0,4,0,0,0xff,0xc0,0,11,8,4,56,7,128,3,0,0,0,0,0,0,0])+bytes(2000)+bytes([0xff,0xd9]))"
[ "$(up icons image/jpeg photo.jpg)" = 415 ] || fail icon-jpeg-415
[ "$(up icons text/plain scen.json)" = 415 ] || fail icon-text-415
[ "$(up background image/jpeg photo.jpg)" = 201 ] || fail bg-jpeg
[ "$(up background image/png i.png)" = 201 ] || fail bg-png
[ "$(up background image/svg+xml ok.svg)" = 415 ] || fail bg-svg-415
[ "$(up background image/jpeg bigbg.bin)" = 413 ] || fail bg-413
curl -fs "$U/bg/u/b1.jpg" | cmp -s - photo.jpg || fail bg-get
# path traversal
[ "$(code -X DELETE -H "$H" "$U/api/v1/backgrounds/..%2Fconfig.json")" = 400 ] || fail trav-del
[ "$(code --path-as-is -X DELETE -H "$H" "$U/api/v1/backgrounds/..")" = 400 ] || fail trav-del2
[ "$(code -X DELETE -H "$H" "$U/api/v1/icons/u1.png%2F..%2F..%2Fconfig.json")" = 400 ] || fail trav-del3
for p in /icon/..%2Fconfig.json /icon/../config.json /bg/u/..%2F..%2Fconfig.json /bg/b/..%2Fbg.jpg /bg/p/x%00.svg; do
  [ "$(code --path-as-is "$U$p")" = 404 ] || fail "trav-get $p"; done
ls run-data/config.json >/dev/null || fail config-gone
# background in use is reset on delete
curl -fs -X PUT -H "$H" --data '{"background":{"kind":"upload","value":"b1.jpg","blur":6},"tile_alpha":70}' "$U/api/v1/settings" >/dev/null || fail set-bg
[ "$(code -X PUT -H "$H" --data '{"background":{"kind":"upload","value":"../x.jpg"}}' "$U/api/v1/settings")" = 422 ] || fail bg-value-validated
[ "$(code -X DELETE -H "$H" "$U/api/v1/backgrounds/b1.jpg")" = 200 ] || fail bg-del
[ "$(st 'd["settings"]["background"]["kind"]')" = color ] || fail bg-reset
[ "$(code -X DELETE -H "$H" "$U/api/v1/backgrounds/b1.jpg")" = 404 ] || fail bg-del-404
for i in $(seq 11); do up background image/png i.png >/dev/null; done
[ "$(up background image/png i.png)" = 409 ] || fail bg-count-limit
# built-ins
# built-ins: patterns only (photos removed after the M4 console test), with their intrinsic size
[ "$(st '"photos" in d["media"]')" = False ] || fail photos-gone
[ "$(st 'len(d["media"]["patterns"])')" -ge 6 ] || fail patterns
[ "$(st 'all(p["w"]>0 and p["h"]>0 for p in d["media"]["patterns"])')" = True ] || fail pattern-size
[ "$(code "$U/bg/b/bokeh.jpg")" = 404 ] || fail builtin-photo-gone
curl -fsI "$U/bg/p/dots.svg" | grep -qi 'image/svg' || fail builtin-pattern
[ ! -e run-data/bg ] || fail no-photo-dir
# export -> import keeps the M4 settings
curl -fs -X PUT -H "$H" --data '{"background":{"kind":"pattern","value":"hex","blur":3},"tile_alpha":55,"theme":"light","accent":"#ff8800"}' "$U/api/v1/settings" >/dev/null
curl -fs "$U/api/v1/export" > exp.json
curl -fs -X PUT -H "$H" --data '{"theme":"dark","tile_alpha":100}' "$U/api/v1/settings" >/dev/null
curl -fs -X POST -H "$H" -H 'Content-Type: application/json' --data-binary @exp.json "$U/api/v1/import" >/dev/null || fail import
[ "$(st 'd["settings"]["tile_alpha"],d["settings"]["theme"],d["settings"]["background"]["blur"]')" = "(55, 'light', 3)" ] || fail roundtrip
# ---- M2 x M4 junction: scan and PM share the interface address, 501 stubs are gone ----
[ "$(st 'd["server"]["host_ip"]==d["scan"].get("hostIp",d["server"]["host_ip"])')" = True ] || fail scan-same-host-ip
grep -q "pldmgr: $IP:" run-data/log/ps5-dash.log || fail pm-same-host-ip
[ "$(curl -s -o /dev/null -w '%{http_code}' -X POST -H "$H" --data '{"mode":"quick"}' "$U/api/v1/scan")" = 202 ] || fail scan-202
waitfor scan-idle "st 'd[\"scan\"][\"status\"]'" idle
[ "$(st 'any(t["kind"]!="manual" for t in d["tiles"])')" = True ] || fail scan-found
[ "$(curl -s -o /dev/null -w '%{http_code}' "$U/api/v1/shortcut")" = 200 ] || fail shortcut-200
[ "$(st 'all(sorted(t["actions"])==["delete","hide","launch","open","stop"] for t in d["tiles"])')" = True ] || fail actions-merged
echo "M4-API OK"
