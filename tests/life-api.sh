#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Lifecycle end-to-end on the host server with a mock Payload Manager: slow start, scan during the start, stop, a
# process that ignores SIGTERM, a leftover process whose socket still accepts, failed starts, start from outside.
#   tests/life-api.sh build/host/ps5-dash          LIFE_SLOW=1: also real 20 s and 45 s starts
set -euo pipefail
BIN="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PORT=$((38000 + RANDOM % 1500)); PMPORT=$((PORT + 1600)); SVC=$((PORT + 3200))
DIR="$(mktemp -d)"; cd "$DIR"
PIDS=""
[ -z "${LIFE_SLOW:-}" ] || LIFE_START_MS=60000
SM="${LIFE_START_MS:-9000}"; LIM=$((SM / 1000 + 5))
cleanup() { for p in $PIDS $(cut -d: -f1 procs 2>/dev/null); do kill -9 "$p" 2>/dev/null || true; done; }
trap cleanup EXIT
fail() { echo "LIFE-API FAIL: $*"; tail -25 run-data/log/ps5-dash.log 2>/dev/null; exit 1; }
U="http://127.0.0.1:$PORT"; H='X-PS5Dash-Request: 1'
now() { python3 -c 'import time;print(int(time.time()*1000))'; }
tile() { curl -fs "$U/api/v1/state" | python3 -c "import json,sys; t=[x for x in json.load(sys.stdin)['tiles'] if x['id']=='$TR'][0]; print(eval(sys.argv[1]))" "$1"; }
state() { tile 't["state"]'; }
# waitstate <name> <state> <max s>
waitstate() { local e=$(( $(now) + $3 * 1000 )); while [ "$(now)" -lt $e ]; do [ "$(state)" = "$2" ] && return 0; sleep 0.1; done; fail "$1: wanted $2 got $(state)"; }
post() { curl -s -w ' %{http_code}' -X POST -H "$H" "$U/api/v1/$1"; }
cat > svc.py <<'P'
import signal, socket, sys, time
ip, port, delay, mode = sys.argv[1], int(sys.argv[2]), float(sys.argv[3]), sys.argv[4]
if mode == 'stubborn':
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    open('stubborn.ready', 'w').close()
time.sleep(delay)
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind((ip, port)); s.listen(16); keep = []
while True:
    c, _ = s.accept()
    if mode == 'silent': keep.append(c); continue
    c.recv(4096); c.sendall(b'HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok'); c.close()
P
# svc <delay> <mode> [stat]: starts the service and lists it as a process
svc() { python3 svc.py "$IP" $SVC "$1" "$2" & LAST=$!; disown; echo "$LAST:Transmission.elf${3:+:$3}" > procs; }
: > procs
cat > scen.json <<J
{"info":{"version":"0.6.6","api":1,"enabled":true},
 "status":{"transmission-ps5":{"installed":true,"slots":[{"slot":"repo/transmission-ps5@1","kind":"repo"}]}}}
J
PS5DASH_PORT=$PORT PS5DASH_PM_PORT=$PMPORT PS5DASH_PM_INFO_S=1 PS5DASH_TEST_PROCS_FILE="$DIR/procs" PS5DASH_START_MS="$SM" \
  PS5DASH_STOP_GRACE_MS=4000 "$BIN" 2>>stderr.txt & PIDS="$PIDS $!"
for i in $(seq 50); do curl -fs "$U/api/v1/info" >/dev/null 2>&1 && break; sleep 0.1; done
IP=$(curl -fs "$U/api/v1/info" | python3 -c 'import json,sys; print(json.load(sys.stdin)["host_ip"])')
python3 "$ROOT/tests/mock_pm.py" "$IP" $PMPORT scen.json & PIDS="$PIDS $!"
TR=$(curl -fs -X POST -H "$H" --data "{\"signatureId\":\"transmission\",\"url\":\"http://{host}:$SVC/\",\"check\":{\"type\":\"http\",\"port\":$SVC,\"path\":\"/\"}}" "$U/api/v1/tiles" | python3 -c 'import json,sys; print(json.load(sys.stdin)["tile"]["id"])')
waitstate initial offline 5
for i in $(seq 300); do [ "$(tile 't["actions"]["launch"]')" = True ] && break; sleep 0.1; done
[ "$(tile 't["actions"]["launch"]')" = True ] || fail launch-never-offered
curl -sN "$U/api/v1/events" > ev.txt & PIDS="$PIDS $!"

# ---- slow start (5 s) with a manual scan in the middle ----
LR=$(post "tiles/$TR/launch"); [ "$(printf '%s' "$LR" | grep -c ' 202')" = 1 ] || { echo "$LR" | head -5; fail launch-202; }
T0=$(now); svc 5 normal
[ "$(state)" = starting ] || fail "starting right after launch: $(state)"
[ "$(tile 't["actions"]["launch"]')" = False ] || fail launch-hidden-while-starting
post "tiles/$TR/launch" | grep -q '"busy".* 409' || fail second-launch-busy
sleep 1.5; post scan | grep -q ' 202' || fail scan
sleep 1; [ "$(state)" = starting ] || fail "scan broke the start: $(state)"
waitstate slow-start online 8
D=$(( $(now) - T0 )); [ $D -lt 8000 ] || fail "online after $D ms"
grep -q "lifecycle: $TR launch -> starting" run-data/log/ps5-dash.log || fail log-launch
grep -qE "lifecycle: $TR online after [0-9]+ ms" run-data/log/ps5-dash.log || fail log-online
echo "LIFE-API slow start OK ($D ms)"

# ---- stop, twice; then launch again at once ----
post "tiles/$TR/stop" | grep -q '"stopped":1,"stuck":0,"already":false} 200' || fail stop
[ "$(state)" = offline ] || fail "offline right after stop: $(state)"
[ "$(tile 't["actions"]["launch"], t["actions"]["stop"]')" = "(True, False)" ] || fail actions-after-stop
post "tiles/$TR/stop" | grep -q '"already":true} 200' || fail stop-idempotent
post "tiles/$TR/launch" | grep -q ' 202' || fail relaunch; rm -f stubborn.ready; svc 0 stubborn
for i in $(seq 100); do [ -f stubborn.ready ] && break; sleep 0.1; done; [ -f stubborn.ready ] || fail stubborn-not-ready
waitstate relaunch online 5
# ---- ignores SIGTERM: 202, "stopping", SIGKILL after the grace time, result by SSE ----
sleep 0.5
SR=$(post "tiles/$TR/stop")
if printf '%s' "$SR" | grep -q '"stopping":true} 202'; then
  [ "$(state)" = stopping ] || fail "stopping: $(state)"
  post "tiles/$TR/stop" | grep -q '"busy".* 409' || fail stop-busy
  waitstate slow-stop offline 6
  for i in $(seq 30); do grep -q '"action":"stop","status":"done"' ev.txt && break; sleep 0.1; done
  grep -q '"action":"stop","status":"done"' ev.txt || fail stop-task-event
else
  # a loaded runner can hold the POST until the SIGKILL grace time has passed: then the result comes in the answer itself
  printf '%s' "$SR" | grep -q '"stopped":1,"stuck":0.* 200' || { echo "stop response: $SR"; fail slow-stop-result; }
  waitstate slow-stop offline 6
fi
kill -0 $LAST 2>/dev/null && fail stubborn-alive
echo "LIFE-API stop OK"

# ---- leftover of an old copy: listed in state 4, its socket accepts, nobody answers ----
svc 0 silent 4; sleep 1.5; post scan >/dev/null; sleep 2.5
[ "$(state)" = offline ] || fail "leftover socket shown as $(state)"
post "tiles/$TR/stop" | grep -q '"stopped":0,"stuck":1,"already":true} 200' || fail stop-leftover
kill -0 $LAST 2>/dev/null || fail leftover-was-killed
post "tiles/$TR/launch" | grep -q ' 202' || fail launch-3
waitstate port-busy failed $LIM
[ "$(tile 't["stateReason"]')" = port_busy ] || fail "reason $(tile 't["stateReason"]')"
[ "$(tile 't["actions"]["launch"]')" = True ] || fail launch-after-failed
curl -fs "$U/api/v1/state" | python3 "$ROOT/tests/state_schema.py" || fail "state schema (failed)"
kill -9 $LAST; : > procs
# ---- Payload Manager error, start that never answers ----
sed -i.b 's/"status"/"fail":{"launch:transmission-ps5":"launch_failed"},"status"/' scen.json
post "tiles/$TR/launch" >/dev/null; waitstate pm-error failed 3
[ "$(tile 't["stateReason"]')" = launch_failed ] || fail pm-reason
mv scen.json.b scen.json
post scan >/dev/null; waitstate refresh-clears-failed offline 4
post "tiles/$TR/launch" >/dev/null; waitstate no-process failed $LIM
[ "$(tile 't["stateReason"]')" = no_process ] || fail "reason $(tile 't["stateReason"]')"
echo "LIFE-API failures OK"

# ---- started from outside (Payload Manager page): the new process alone makes it "starting" ----
post scan >/dev/null; waitstate plain-offline offline 4
svc 4 normal; waitstate outside starting 5; waitstate outside-online online 6
curl -fs "$U/api/v1/diag" | python3 -c 'import json,sys; e=[x["event"] for x in json.load(sys.stdin)["lifecycle"]]; assert {"launch","online","stop","stopped","failed","starting"} <= set(e), e' || fail diag
if [ -n "${LIFE_SLOW:-}" ]; then for d in 20 45; do
  post "tiles/$TR/stop" >/dev/null; waitstate s offline 8; post "tiles/$TR/launch" >/dev/null; T0=$(now); svc $d normal
  waitstate "slow $d" online $((d + 3)); echo "LIFE-API start $d s: online after $(( $(now) - T0 )) ms"; done; fi
echo "LIFE-API OK"
