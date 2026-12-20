#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# M2 end-to-end on the host build: shortcut at start (deeplink = interface address), POST scan + SSE "scan",
# a service on the interface address found as an unknown (hidden) tile, pinned, then online through health.
#   tests/m2-api.sh build/host/ps5-dash
set -uo pipefail
BIN="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
PORT=$(( 30000 + RANDOM % 5000 ))
DIR="$(mktemp -d)"; cd "$DIR"
PIDS=""
cleanup() { for p in $PIDS; do kill "$p" 2>/dev/null || true; done; }
trap cleanup EXIT
fail() { echo "M2-API FAIL: $*"; tail -20 run-data/log/ps5-dash.log 2>/dev/null; exit 1; }
U="http://127.0.0.1:$PORT"; H='X-PS5Dash-Request: 1'
code() { curl -s -o /dev/null -w '%{http_code}' "$@"; }
js() { python3 -c "import json,sys; d=json.load(sys.stdin); print(eval(sys.argv[1]))" "$1"; }
mkdir -p run-data
PS5DASH_PORT=$PORT PS5DASH_APP_ROOT="$DIR/app" "$BIN" 2>>stderr.txt & PIDS="$PIDS $!"
for i in $(seq 50); do curl -fs "$U/api/v1/info" >/dev/null 2>&1 && break; sleep 0.1; done
IP=$(curl -fs "$U/api/v1/info" | js 'd["host_ip"]')
NET=$(curl -fs "$U/api/v1/info" | js 'd["network"]')
[ "$NET" = True ] || { echo "M2-API SKIP: no network interface"; exit 0; }
# shortcut: created at start with the interface address
for i in $(seq 50); do [ "$(curl -fs "$U/api/v1/shortcut" | js 'd["state"]')" = installed ] && break; sleep 0.1; done
[ "$(curl -fs "$U/api/v1/shortcut" | js 'd["deeplink"]')" = "http://$IP:$PORT/" ] || fail shortcut-deeplink
grep -q "\"deeplinkUri\": \"http://$IP:$PORT/\"" app/DASH10000/sce_sys/param.json || fail param-json
[ "$(code -X POST -H "$H" --data '{"action":"reinstall"}' "$U/api/v1/shortcut")" = 202 ] || fail shortcut-post
[ "$(code -X POST -H "$H" --data '{"action":"nope"}' "$U/api/v1/shortcut")" = 422 ] || fail shortcut-422
# state carries scan + shortcut + host_ip
curl -fs "$U/api/v1/state" | js 'd["scan"]["available"] and d["server"]["host_ip"]' | grep -q "$IP" || fail state-scan
# a service on the interface address only
SP=$(( PORT + 200 ))
python3 -m http.server --bind "$IP" $SP >/dev/null 2>&1 & HS=$!; PIDS="$PIDS $HS"
# readiness, not a fixed sleep: python can take seconds to start on a loaded machine
for i in $(seq 100); do curl -fs -o /dev/null "http://$IP:$SP/" && break; sleep 0.1; done
curl -fs -o /dev/null "http://$IP:$SP/" || fail http-server-start
REV=$(curl -fs "$U/api/v1/settings" | js 'd["rev"]')
curl -fs -X PUT -H "$H" --data "{\"rev\":$REV,\"settings\":{\"scan\":{\"extra_ports\":[$SP],\"exclude_ports\":[]}}}" "$U/api/v1/settings" >/dev/null || fail settings
curl -sN --max-time 4 "$U/api/v1/events" > sse.txt & SSE=$!
sleep 0.3
[ "$(code -X POST -H "$H" --data '{"mode":"bogus"}' "$U/api/v1/scan")" = 422 ] || fail scan-422
# a scan triggered by the settings change may still run: wait until idle (a running scan ignores the request)
scan_idle() { for i in $(seq 150); do [ "$(curl -fs "$U/api/v1/state" | js 'd["scan"]["status"]')" = idle ] && return 0; sleep 0.1; done; return 1; }
scan_idle || fail scan-idle
curl -fs -X POST -H "$H" --data '{"mode":"quick"}' "$U/api/v1/scan" | js 'd["ok"]' | grep -q True || fail scan-post
tid=""
for round in 1 2 3; do
  for i in $(seq 100); do
    tid=$(curl -fs "$U/api/v1/state" | js "next((t['id'] for t in d['tiles'] if t.get('discovery',{}).get('port')==$SP), '')")
    [ -n "$tid" ] && break 2
    [ $i -gt 5 ] && [ "$(curl -fs "$U/api/v1/state" | js 'd["scan"]["status"]')" = idle ] && break
    sleep 0.1
  done
  # the scan finished without the service (it started before the settings applied): scan again
  scan_idle; curl -fs -X POST -H "$H" --data '{"mode":"quick"}' "$U/api/v1/scan" >/dev/null
done
[ "$tid" = "unk:$SP" ] || fail "unknown tile ($tid)"
curl -fs "$U/api/v1/state" | js "[t for t in d['tiles'] if t['id']=='unk:$SP'][0]['hidden']" | grep -q True || fail unknown-hidden
wait $SSE 2>/dev/null
grep -q '^event: scan' sse.txt || fail sse-scan
[ "$(code -X POST -H "$H" "$U/api/v1/discovered/nope/pin")" = 404 ] || fail pin-404
NEW=$(curl -fs -X POST -H "$H" "$U/api/v1/discovered/unk%3A$SP/pin" | js 'd["tile"]["id"]') || fail pin
case "$NEW" in man:u*) ;; *) fail "pin id $NEW";; esac
for i in $(seq 50); do [ "$(curl -fs "$U/api/v1/state" | js "[t['state'] for t in d['tiles'] if t['id']=='$NEW'][0]")" = online ] && break; sleep 0.2; done
[ "$(curl -fs "$U/api/v1/state" | js "[t['state'] for t in d['tiles'] if t['id']=='$NEW'][0]")" = online ] || fail pinned-online
curl -fs "$U/api/v1/state" | js "len([t for t in d['tiles'] if t['id']=='unk:$SP'])" | grep -q '^0$' || fail pinned-covers
[ -s run-data/state.json ] || fail state-json
echo "M2-API OK (port $PORT, interface $IP)"
