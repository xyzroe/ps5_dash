#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# End-to-end test of the host ps5-dash server (M1): UI + gzip/ETag, CSRF, tiles CRUD, persistence across restart,
# health online/offline, SSE, export/import, fallback port with notice, takeover by a second copy, dev mode.
#   tests/m1-api.sh build/host/ps5-dash
set -euo pipefail
BIN="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
PORT=$((25000 + RANDOM % 4000))
DIR="$(mktemp -d)"; cd "$DIR"
PIDS=""
cleanup() { for p in $PIDS; do kill "$p" 2>/dev/null || true; done; }
trap cleanup EXIT
fail() { echo "M1-API FAIL: $*"; tail -25 run-data/log/ps5-dash.log 2>/dev/null; exit 1; }
start() { PS5DASH_PORT=$1 "$BIN" 2>>stderr.txt & LAST=$!; PIDS="$PIDS $LAST"
  for i in $(seq 50); do curl -fs "http://127.0.0.1:$1/api/v1/info" >/dev/null 2>&1 && return 0; sleep 0.1; done; fail "start on $1"; }
tstate() { curl -fs "$U/api/v1/state" | python3 -c 'import json,sys; print(next((t["state"] for t in json.load(sys.stdin)["tiles"] if t["id"]==sys.argv[1]), "none"))' "$1"; }
code() { curl -s -o /dev/null -w '%{http_code}' "$@"; }
U="http://127.0.0.1:$PORT"; H='X-PS5Dash-Request: 1'; J='Content-Type: application/json'

start $PORT; P1=$LAST
# UI
curl -fs "$U/" | grep -q '<div id="app"' || fail index
JS=$(curl -fs "$U/" | sed -n 's/.*src="\(\/assets\/app-[^"]*\.js\)".*/\1/p'); [ -n "$JS" ] || fail js-name
curl -fsD h.txt -H 'Accept-Encoding: gzip' "$U$JS" -o app.js.gz || fail js
grep -qi 'Content-Encoding: gzip' h.txt || fail gzip
grep -qi 'max-age=31536000' h.txt || fail immutable
ET=$(sed -n 's/^ETag: \(.*\)\r$/\1/Ip' h.txt); [ "$(code -H "If-None-Match: $ET" "$U$JS")" = 304 ] || fail etag-304
curl -fsI "$U/" | grep -qi 'no-cache' || fail html-no-cache
[ "$(code "$U/nope.txt")" = 404 ] || fail static-404
[ "$(code "$U/../etc/passwd")" = 404 ] || [ "$(code "$U/../etc/passwd")" = 400 ] || fail traversal
# CSRF
[ "$(code -X POST -H "$J" --data '{"name":"x","url":"http://{host}:1/"}' "$U/api/v1/tiles")" = 403 ] || fail csrf-no-marker
[ "$(code -X POST -H 'Origin: http://evil.example' -H "$H" --data '{}' "$U/api/v1/tiles")" = 403 ] || fail csrf-origin
[ "$(code -X POST -H "Origin: http://127.0.0.1:$PORT" --data '{"name":"o","url":"http://{host}:1/","check":{"type":"none"}}' "$U/api/v1/tiles")" = 201 ] || fail same-origin
# tiles CRUD + health
IP=$(curl -fs "$U/api/v1/info" | python3 -c "import sys,json;print(json.load(sys.stdin)['host_ip'])")
# services are reached on the interface address (netif.h), never on loopback
python3 -m http.server --bind "$IP" $((PORT+100)) >/dev/null 2>&1 & HS=$!; PIDS="$PIDS $HS"
for i in $(seq 100); do curl -fs -o /dev/null "http://$IP:$((PORT+100))/" && break; sleep 0.1; done   # ready, not a fixed sleep
curl -fs -X POST -H "$H" -H "$J" --data "{\"name\":{\"en\":\"Web\",\"ru\":\"Web (ru)\"},\"url\":\"http://{host}:$((PORT+100))/\"}" "$U/api/v1/tiles" | grep -q '"id":"man:u2"' || fail add
[ "$(code -X POST -H "$H" --data '{"name":"","url":"http://x/"}' "$U/api/v1/tiles")" = 422 ] || fail add-invalid
curl -fs -X PATCH -H "$H" --data '{"name":{"en":"Web2"}}' "$U/api/v1/tiles/man%3Au2" | grep -q '"Web2"' || fail patch
for i in $(seq 75); do [ "$(tstate man:u2)" = online ] && break; sleep 0.2; done
[ "$(tstate man:u2)" = online ] || fail health-online
curl -sN --max-time 9 "$U/api/v1/events" > sse.txt & SSE=$!
sleep 0.5; kill $HS; T0=$(date +%s)
for i in $(seq 80); do [ "$(tstate man:u2)" = offline ] && break; sleep 0.1; done
[ "$(tstate man:u2)" = offline ] || fail health-offline
T1=$(date +%s); [ $((T1 - T0)) -le 7 ] || fail "offline took $((T1 - T0)) s"
wait $SSE 2>/dev/null || true
grep -q 'event: hello' sse.txt || fail sse-hello
grep -q 'event: state' sse.txt || fail sse-state
ETAG=$(curl -fsD - "$U/api/v1/state" -o /dev/null | sed -n 's/^ETag: \(.*\)\r$/\1/Ip')
[ "$(code -H "If-None-Match: $ETAG" "$U/api/v1/state")" = 304 ] || fail state-304
curl -fs -X PUT -H "$H" --data '{"lang":"ru","tile_size":"l"}' "$U/api/v1/settings" | grep -q '"tile_size":"l"' || fail settings
# export -> delete -> import
curl -fs "$U/api/v1/export" -o export.json || fail export
[ "$(code -X DELETE -H "$H" "$U/api/v1/tiles/man:u2")" = 200 ] || fail delete
curl -fs "$U/api/v1/state" | grep -q 'man:u2' && fail deleted-still-there
curl -fs -X POST -H "$H" -H "$J" --data @export.json "$U/api/v1/import" | grep -q '"ok":true' || fail import
curl -fs "$U/api/v1/state" | grep -q '"Web2"' || fail import-content
[ "$(code -X POST -H "$H" "$U/api/v1/tiles/man:u2/launch")" = 409 ] || fail launch-no-pm-id   # M4: tile without pm_id
[ "$(code "$U/api/v1/shortcut")" = 200 ] || fail shortcut-get
curl -fs "$U/api/v1/diag" | grep -q '"log"' || fail diag
# persistence: restart (takeover by a new copy) keeps tiles and settings
start $PORT; P2=$LAST
for i in $(seq 60); do kill -0 $P1 2>/dev/null || break; sleep 0.1; done
kill -0 $P1 2>/dev/null && fail "first copy still running"
curl -fs "$U/api/v1/info" | grep -q '"took_over":true' || fail takeover
curl -fs "$U/api/v1/state" | grep -q '"Web2"' || fail persist-tiles
curl -fs "$U/api/v1/settings" | grep -q '"lang":"ru"' || fail persist-settings
[ -s run-data/config.json.bak ] || fail bak
# fallback port: base held by a foreign service -> next port + notice
FP=$((PORT+200))
python3 -m http.server --bind 0.0.0.0 $FP >/dev/null 2>&1 & FS=$!; PIDS="$PIDS $FS"
for i in $(seq 100); do curl -fs -o /dev/null "http://127.0.0.1:$FP/" && break; sleep 0.1; done
mkdir -p second && cd second
PS5DASH_PORT=$FP "$BIN" 2>>../stderr.txt & P3=$!; PIDS="$PIDS $P3"
for i in $(seq 60); do curl -fs "http://127.0.0.1:$((FP+1))/api/v1/info" >/dev/null 2>&1 && break; sleep 0.1; done
curl -fs "http://127.0.0.1:$((FP+1))/api/v1/state" | grep -q '"code":"fallback_port"' || fail fallback-notice
curl -fs "http://127.0.0.1:$((FP+1))/api/v1/info" | grep -q '"fallback_port":true' || fail fallback-info
# dev mode: run-data/www overrides embedded files
kill $P3; wait $P3 2>/dev/null || true
mkdir -p run-data/www && echo 'DEV-INDEX' > run-data/www/index.html
PS5DASH_PORT=$FP "$BIN" 2>>../stderr.txt & P4=$!; PIDS="$PIDS $P4"
for i in $(seq 60); do curl -fs "http://127.0.0.1:$((FP+1))/" 2>/dev/null | grep -q DEV-INDEX && break; sleep 0.1; done
curl -fs "http://127.0.0.1:$((FP+1))/" | grep -q DEV-INDEX || fail dev-mode
curl -fs "http://127.0.0.1:$((FP+1))/api/v1/state" | grep -q '"code":"dev_mode"' || fail dev-notice
cd /; rm -rf "$DIR"
echo "M1-API OK (port $PORT)"
