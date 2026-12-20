#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Single instance across our ELFs (12.60 report: a new copy went to 10004 instead of taking 10000 over):
# two copies in a row -> the second takes the SAME port, the first exits, nobody on a fallback port; probe <-> main
# take each other over; a foreign holder -> fallback, then back to the base port as soon as it is free.
#   tests/instance.sh build/host/ps5-dash build/host/ps5-dash-probe
set -uo pipefail
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
MAIN="$(abs "$1")"; PROBE="$(abs "$2")"
PORT=$((30000 + RANDOM % 5000))
DIR="$(mktemp -d)"; cd "$DIR"; mkdir -p a b c d
PIDS=""
cleanup() { kill $PIDS 2>/dev/null; wait 2>/dev/null; cd /; rm -rf "$DIR"; }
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
echo "INSTANCE OK (port $PORT)"
