#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Smoke test of the host probe server: endpoints, CSRF, report download, single-instance takeover.
#   tests/smoke.sh build/host/ps5-dash-probe
set -euo pipefail
BIN="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
PORT=$((20000 + RANDOM % 5000))
DIR="$(mktemp -d)"; cd "$DIR"
fail() { echo "SMOKE FAIL: $*"; cat run-data/log/*.log 2>/dev/null | tail -20; kill $P1 $P2 2>/dev/null || true; exit 1; }
PS5DASH_PORT=$PORT "$BIN" 2>/dev/null & P1=$!
for i in $(seq 50); do curl -fs "http://127.0.0.1:$PORT/api/v1/info" >/dev/null 2>&1 && break; sleep 0.1; done
U="http://127.0.0.1:$PORT"
curl -fs "$U/api/v1/info" | grep -q '"app":"ps5-dash-probe"' || fail info
curl -fs "$U/" | grep -q 'ps5-dash' || fail hello
curl -fs "$U/probe" | grep -q 'Запустить всё' || fail probe-page
[ "$(curl -s -o /dev/null -w '%{http_code}' -X POST "$U/probe/api/run?id=S1")" = 403 ] || fail csrf
H='X-PS5Dash-Request: 1'
curl -fs -X POST -H "$H" "$U/probe/api/run?id=S1" | grep -q '"status":"SKIP"' || fail run-s1
curl -fs -X POST -H "$H" "$U/probe/api/run?id=S6&action=create" | grep -q '"id":"S6.create"' || fail run-s6
[ "$(curl -s -o /dev/null -w '%{http_code}' -X POST -H "$H" "$U/probe/api/run?id=S6&action=format")" = 400 ] || fail s6-bad
curl -fs -X POST -H "$H" "$U/probe/api/run?id=S8" | grep -q '"id":"S8"' || fail run-s8
curl -fs -X POST -H "$H" -H 'Content-Type: application/json' --data '{"ua":"x","s3":{"auto":{"fetch":true}}}' "$U/probe/api/client?slot=ps5" | grep -q ok || fail client
[ "$(curl -s -o /dev/null -w '%{http_code}' -X POST -H "$H" --data '{bad' "$U/probe/api/client")" = 400 ] || fail client-bad
curl -fsD hdr.txt "$U/probe/report.json?download=1" -o report.json || fail report
grep -qi 'Content-Disposition: attachment' hdr.txt || fail disposition
python3 -c 'import json,sys; r=json.load(open("report.json")); assert r["schema"]==1 and r["items"]["S1"]["status"]=="SKIP" and r["client"]["ps5"]["s3"]["auto"]["fetch"] is True and "S6.create" in r["items"], r' || fail report-content
[ -s run-data/probe-report.json ] || fail report-file
# SSE: at least one tick within 3 s
curl -sN --max-time 3 "$U/probe/api/events" > sse.txt || true
grep -q 'event: tick' sse.txt || fail sse
# second copy takes the port over, the first exits
PS5DASH_PORT=$PORT "$BIN" 2>/dev/null & P2=$!
for i in $(seq 60); do kill -0 $P1 2>/dev/null || break; sleep 0.1; done
kill -0 $P1 2>/dev/null && fail "first copy still running"
for i in $(seq 50); do curl -fs "$U/api/v1/info" 2>/dev/null | grep -q '"took_over":true' && break; sleep 0.1; done
curl -fs "$U/api/v1/info" | grep -q '"took_over":true' || fail takeover
kill $P2; wait $P2 2>/dev/null || true
cd /; rm -rf "$DIR"
echo "SMOKE OK (port $PORT)"
