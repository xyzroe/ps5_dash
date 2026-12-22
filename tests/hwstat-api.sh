#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# PS5 status end-to-end on the host server with mock sensors: GET /hw (schema, no identifiers, pending -> ok), polling
# only while watched (GET or SSE ?hw=1), SSE topic, hw_enabled, a hung call, a crash inside a call, reset.
#   tests/hwstat-api.sh build/host/ps5-dash
set -euo pipefail
BIN="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PORT=$((36500 + RANDOM % 2000))
DIR="$(mktemp -d)"; cd "$DIR"
PID=""; SPID=""
cleanup() { for p in $PID $SPID; do kill "$p" 2>/dev/null || true; done; }
trap cleanup EXIT
fail() { echo "HWSTAT-API FAIL: $*"; tail -20 run-data/log/ps5-dash.log 2>/dev/null; exit 1; }
U="http://127.0.0.1:$PORT/api/v1"; H='X-PS5Dash-Request: 1'
export PS5DASH_PORT=$PORT PS5DASH_HW_TICK_MS=600 PS5DASH_HW_KEEP_MS=1500 PS5DASH_HW_HANG_MS=700 PS5DASH_HW_COUNT="$DIR/count" PS5DASH_PM_PORT=1
start() { env PS5DASH_HW_MOCK="${1:-}" "$BIN" 2>>stderr.txt & PID=$!; for i in $(seq 100); do curl -fs "$U/info" >/dev/null 2>&1 && return 0; sleep 0.1; done; fail "no start"; }
stop() { kill "$PID" 2>/dev/null || true; wait "$PID" 2>/dev/null || true; PID=""; }
code() { curl -s -o /dev/null -w '%{http_code}' "$@"; }
hw() { curl -fs "$U/hw" | python3 -c "import json,sys; g=json.load(sys.stdin)['groups']; print(eval(sys.argv[1]))" "$1"; }
waitfor() { for i in $(seq 60); do [ "$(hw "$1" 2>/dev/null)" = "$2" ] && return 0; sleep 0.1; done; fail "$1: wanted $2, got $(hw "$1")"; }
calls() { wc -c < count 2>/dev/null | tr -d ' ' || echo 0; }

start; : > count
# nobody looks: no sensor call at all, also with an ordinary event stream open
curl -sN "$U/events" > plain.txt & SPID=$!
sleep 1.5; [ "$(calls)" = 0 ] || fail "sensors read without a viewer: $(calls)"
# first answer: pending at once, then numbers; the CPU load needs a second poll
curl -fs "$U/hw" > first.json; python3 "$ROOT/tests/hw_schema.py" < first.json || fail "schema (first)"
grep -q '"status":"pending"' first.json || fail "first answer not pending"
waitfor 'g["temps"]["status"]+g["storage"]["status"]' okok
waitfor 'g["cpu"]["status"]' ok
waitfor 'len(g["game"].get("top",[]))>2' True
curl -fs "$U/hw" | tee ok.json | python3 "$ROOT/tests/hw_schema.py" || fail "schema (ok)"
[ "$(hw 'g["system"]["model"]+g["game"]["title_id"]+str(len(g["storage"]["disks"]))')" = CFI-1216APPSA012342 ] || fail "values"
# the last GET was long ago: polling stops
sleep 2.5; A=$(calls); sleep 1.5; [ "$(calls)" = "$A" ] || fail "still polling after the last GET"
grep -q "^event: hw" plain.txt && fail "hw event on a plain stream"
kill $SPID; wait $SPID 2>/dev/null || true
# SSE ?hw=1: full document first, then changes; polling runs as long as the stream and stops with it
curl -sN "$U/events?hw=1" > sse.txt & SPID=$!
sleep 3.2; B=$(calls); [ "$B" -gt "$A" ] || fail "stream does not poll"
sleep 1.3; [ "$(calls)" -gt "$B" ] || fail "polling stopped while the stream is open"
kill $SPID; wait $SPID 2>/dev/null || true; SPID=""
python3 - "$ROOT" <<'P' || fail "sse"
import json, sys
sys.path.insert(0, sys.argv[1] + '/tests'); from hw_schema import verify
ev = [b.split('\n') for b in open('sse.txt').read().split('\n\n')]
hw = [l[6:] for b in ev if b[0] == 'event: hw' for l in b[1:] if l.startswith('data: ')]
assert len(hw) >= 4, len(hw)
assert not verify(hw[0]), verify(hw[0])
for h in hw[1:]: assert not verify(h, True), verify(h, True)
assert any('system' not in json.loads(h)['groups'] for h in hw[1:]), 'unchanged groups are sent'
state = {}
for h in hw: state.update(json.loads(h)['groups'])
assert state['cpu']['status'] == 'ok' and state['temps']['status'] == 'ok', state
P
sleep 3; A=$(calls); sleep 1.5; [ "$(calls)" = "$A" ] || fail "still polling after the stream was closed"
# setting: off = 404 hw_disabled, no polling, a stream with hw=1 is an ordinary one
[ "$(curl -fs "$U/state" | python3 -c 'import json,sys; print(json.load(sys.stdin)["settings"]["hw_enabled"])')" = True ] || fail "default"
curl -fs -X PUT -H "$H" --data '{"hw_enabled":false}' "$U/settings" >/dev/null
[ "$(code "$U/hw")" = 404 ] && curl -s "$U/hw" | grep -q hw_disabled || fail "disabled GET"
[ "$(code -X POST -H "$H" "$U/hw/reset")" = 404 ] || fail "disabled reset"
A=$(calls); curl -sN -m 2 "$U/events?hw=1" > off.txt || true
grep -q "event: hello" off.txt && ! grep -q "event: hw" off.txt && [ "$(calls)" = "$A" ] || fail "disabled stream"
[ "$(code -X PUT -H "$H" --data '{"hw_enabled":"x"}' "$U/settings")" = 422 ] || fail "422"
curl -fs -X PUT -H "$H" --data '{"hw_enabled":true}' "$U/settings" >/dev/null
[ "$(code -X POST "$U/hw/reset")" = 403 ] || fail "reset without CSRF header"
stop
# failures stay inside their group
start "fan=missing,power=fail"
waitfor 'g["cooling"].get("reason","")' missing; waitfor 'g["power"].get("reason","")' error; waitfor 'g["cpu"]["status"]' ok
curl -fs "$U/hw" | python3 "$ROOT/tests/hw_schema.py" || fail "schema (errors)"
stop
# a call that comes back late: off, everything else goes on
start "fan=slow"
waitfor 'g["temps"].get("reason","")' hung
waitfor 'g["cooling"].get("reason","")+g["temps"]["status"]' hungok
stop
# after the restart it is still off; reset tries it again
start; waitfor 'g["cooling"].get("reason","")' skipped; waitfor 'g["temps"]["status"]' ok
[ "$(curl -fs -X POST -H "$H" "$U/hw/reset")" = '{"ok":true}' ] || fail reset
waitfor 'g["cooling"]["status"]' ok; [ ! -e run-data/hw-skip.txt ] || fail "skip list left"
stop
# a call that never returns: the server lives, nothing else is polled until the restart, which skips it
start "soc_clock=hang"
waitfor 'g["clocks"].get("reason","")+g["cpu"].get("reason","")' hunghung
[ "$(code "$U/state")" = 200 ] || fail "server"; A=$(calls); sleep 1.5; [ "$(calls)" = "$A" ] || fail "second worker"
stop; start; waitfor 'g["clocks"]["gpu_mhz"] is None and g["clocks"]["cpu_mhz"]' 3500; stop
rm -f run-data/hw-*
# a call that kills the process: found by its marker, skipped by the next start
start "power=crash"; curl -s "$U/hw" >/dev/null || true; wait "$PID" 2>/dev/null || true; PID=""
grep -q sceKernelGetSocPowerConsumption run-data/hw-inflight.txt || fail "no marker"
start; waitfor 'g["power"].get("reason","")' skipped; waitfor 'g["temps"]["status"]' ok
# neither the log nor diag carries values that belong to the page only
curl -fs "$U/diag" > diag.json; ! grep -Eq 'PPSA01234|SceShellUI|CFI-1216A' diag.json run-data/log/ps5-dash.log || fail "title id / process names / model in log or diag"
stop
echo "hwstat-api OK"
