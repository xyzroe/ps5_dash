#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Single instance across our ELFs (12.60 report: a new copy went to 10004 instead of taking 10000 over):
# two copies in a row -> the second takes the SAME port, the first exits, nobody on a fallback port; probe <-> main
# take each other over; a foreign holder -> fallback, then back to the base port as soon as it is free.
#   tests/instance.sh build/host/ps5-dash build/host/ps5-dash-probe
set -uo pipefail
SRC="$(cd "$(dirname "$0")/.." && pwd)"
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
MAIN="$(abs "$1")"; PROBE="$(abs "$2")"
PORT=$((30000 + RANDOM % 5000))
DIR="$(mktemp -d)"; cd "$DIR"; mkdir -p a b c d
PIDS=""
cleanup() { kill $PIDS 2>/dev/null; wait 2>/dev/null; cd /; [ -n "${KEEP:-}" ] || rm -rf "$DIR"; }
trap cleanup EXIT
fail() { echo "INSTANCE FAIL: $*"; tail -15 */run-data/log/*.log 2>/dev/null; exit 1; }
start() { (cd "$1" && PS5DASH_PORT=$PORT PS5DASH_APP_ROOT="$DIR/$1/app" exec "$2" 2>/dev/null) & LAST=$!; PIDS="$PIDS $LAST"; }
up() { for i in $(seq 100); do curl -fs "http://127.0.0.1:$1/api/v1/info" 2>/dev/null | grep -q "$2" && return 0; sleep 0.1; done; return 1; }
gone() { for i in $(seq 100); do kill -0 $1 2>/dev/null || return 0; sleep 0.1; done; return 1; }
nofb() { for p in $(seq $((PORT+1)) $((PORT+9))); do curl -fs -m 1 "http://127.0.0.1:$p/api/v1/info" >/dev/null 2>&1 && return 1; done; return 0; }

start a "$MAIN"; P1=$LAST; up $PORT '"pid":' || up $PORT ps5-dash || fail "first copy not up"
start b "$MAIN"; P2=$LAST
gone $P1 || fail "first copy still running"
up $PORT '"took_over":true' || fail "second copy did not take port $PORT"
nofb || fail "a copy is on a fallback port"
grep -q "fallback" b/run-data/log/*.log 2>/dev/null && fail "fallback in log"
# probe takes the main copy over, then the main copy takes the probe over (different ELFs/versions agree)
start c "$PROBE"; P3=$LAST
gone $P2 || fail "main copy did not quit for the probe"
up $PORT ps5-dash-probe || fail "probe not on $PORT"
start d "$MAIN"; P4=$LAST
gone $P3 || fail "probe did not quit for the main copy"
up $PORT '"took_over":true' || fail "main not on $PORT after probe"
nofb || fail "fallback after probe/main"
kill $P4; gone $P4
# foreign holder -> fallback -> reclaim when it leaves
python3 -m http.server --bind 0.0.0.0 $PORT >/dev/null 2>&1 & FS=$!; PIDS="$PIDS $FS"; sleep 0.7
start a "$MAIN"; P5=$LAST
up $((PORT+1)) '"fallback_port":true' || fail "no fallback with a foreign holder"
kill $FS; wait $FS 2>/dev/null
up $PORT '"fallback_port":false' || fail "did not move back to $PORT"
curl -fs "http://127.0.0.1:$PORT/api/v1/state" | grep -q '"code":"fallback_port"' && fail "fallback notice kept"
curl -fs -m 1 "http://127.0.0.1:$((PORT+1))/api/v1/info" >/dev/null 2>&1 && fail "old fallback port still open"
grep -q "\"deeplinkUri\": \"http://[0-9.]*:$PORT/\"" a/app/DASH10000/sce_sys/param.json || fail "shortcut not rewritten for $PORT"
kill $P5; gone $P5
# 12.60 case: the old copy is STOPPED (stat 4) and never answers HTTP; peers are found by name (host: binary dir)
export PS5DASH_HOST_PEERS="$(dirname "$MAIN")"
start a "$MAIN"; P6=$LAST; up $PORT ps5-dash || fail "copy 6 not up"
kill -STOP $P6
(cd c && PS5DASH_PORT=$((PORT+5)) exec "$PROBE" 2>/dev/null) & P7=$!; PIDS="$PIDS $P7"; up $((PORT+5)) ps5-dash-probe || fail "copy 7 not up"
start b "$MAIN"; P8=$LAST
gone $P6 || fail "stopped copy not terminated"
gone $P7 || fail "copy on another port not terminated"
up $PORT '"took_over":true' || fail "new copy not on $PORT after a stopped holder"
nofb || fail "fallback after a stopped holder"
N=$(ps -axo comm= | grep -c "^$PS5DASH_HOST_PEERS/ps5-dash")
[ "$N" = 1 ] || fail "$N copies running, expected 1"
kill $P8; gone $P8
# a copy deaf to the shutdown request and SIGTERM (old builds): SIGKILL after 3 s, the new copy still ends on the base port
(cd a && PS5DASH_TEST_IGNORE_TERM=1 PS5DASH_PORT=$PORT exec "$MAIN" 2>/dev/null) & P9=$!; PIDS="$PIDS $P9"; up $PORT ps5-dash || fail "copy 9 not up"
start b "$MAIN"; P10=$LAST
gone $P9 || fail "copy deaf to SIGTERM not killed"
up $PORT '"took_over":true' || fail "not on $PORT after a copy deaf to SIGTERM"
grep -q "peer pid $P9 before: still present, ppid" b/run-data/log/*.log || fail "no peer diagnostics in the log"
nofb || fail "fallback after a copy deaf to SIGTERM"
kill $P10; gone $P10
# a copy whose exit hangs after the shutdown request: the port is released FIRST, the new copy takes it at once
mkdir -p f g
(cd f && PS5DASH_TEST_HANG_EXIT=1 PS5DASH_PORT=$PORT exec "$MAIN" 2>/dev/null) & P11=$!; PIDS="$PIDS $P11"; up $PORT ps5-dash || fail "copy 11 not up"
start g "$MAIN"; P12=$LAST
up $PORT '"took_over":true' || fail "not on $PORT after a copy with a hanging exit"
gone $P11 || fail "copy with a hanging exit not killed"
nofb || fail "fallback after a hanging exit"
grep -q "still busy" g/run-data/log/*.log && fail "port reported busy although the old copy released it"
grep -qE "port $PORT free [0-9]+ ms after the shutdown request" g/run-data/log/*.log || fail "HTTP shutdown did not free the port within 1.5 s"
kill $P12; gone $P12
# several copies in a row: one survivor on the base port
for i in 1 2 3 4; do start a "$MAIN"; sleep 0.4; done; LASTP=$LAST
up $PORT '"took_over":true' || fail "last of 4 copies not on $PORT"
sleep 4
N=$(ps -axo comm= | grep -c "^$PS5DASH_HOST_PEERS/ps5-dash")
[ "$N" = 1 ] || { ps -axo pid=,ppid=,stat=,comm= | grep "$PS5DASH_HOST_PEERS/ps5-dash"; echo "last $LASTP"; fail "$N copies running after 4 in a row, expected 1"; }
kill -0 $LASTP 2>/dev/null || fail "the newest copy is not the survivor"
nofb || fail "fallback after 4 copies"
kill $LASTP; gone $LASTP
# a parent carrying a peer name (loader/wrapper) is never signalled by its child
PD="$DIR/peers"; mkdir -p "$PD" e; cp "$MAIN" "$PD/ps5-dash"
cc -o "$PD/ps5-dash-probe" "$(dirname "$0")/parent_wrap.c" 2>/dev/null || cc -o "$PD/ps5-dash-probe" "$SRC/tests/parent_wrap.c" || fail "cc parent_wrap"
export PS5DASH_HOST_PEERS="$PD"
(cd e && PS5DASH_PORT=$PORT exec "$PD/ps5-dash-probe" "$PD/ps5-dash" 2>/dev/null) & PW=$!; PIDS="$PIDS $PW"
up $PORT ps5-dash || fail "child of the wrapper not up"
sleep 4
kill -0 $PW 2>/dev/null || fail "the parent (wrapper) was killed by its child"
grep -q "is our parent: not touched" e/run-data/log/*.log || fail "parent not recognised in the log"
grep -q "signal .* to peer pid $PW " e/run-data/log/*.log && fail "a signal was sent to the parent"
kill $(pgrep -P $PW) $PW 2>/dev/null
echo "INSTANCE OK (port $PORT)"
