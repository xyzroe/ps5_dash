#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Host probe: hardware endpoints (/probe/hw/*), experimental confirm gate, sysctl.txt masking, "hw" in the report.
set -uo pipefail
BIN="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
T="$(mktemp -d)"; cd "$T"
PORT=$((25000 + RANDOM % 5000))
PS5DASH_PORT=$PORT "$BIN" 2>/dev/null & P=$!
trap 'kill $P 2>/dev/null; wait $P 2>/dev/null; rm -rf "$T"' EXIT
U="http://127.0.0.1:$PORT"; H='X-PS5Dash-Request: 1'
for i in $(seq 50); do curl -fs "$U/probe/hw/api/state" >/dev/null 2>&1 && break; sleep 0.1; done
fail() { echo "HW-API FAIL: $1"; exit 1; }
for s in H1 H2 H4 H5 H6; do
  curl -fs -X POST -H "$H" "$U/probe/hw/api/run?id=$s" | python3 -c 'import json,sys; d=json.load(sys.stdin); assert d["status"]=="PASS", d' || fail "$s"
done
[ "$(curl -s -o /dev/null -w '%{http_code}' -X POST -H "$H" "$U/probe/hw/api/run?id=X2")" = 400 ] || fail confirm-gate
curl -fs -X POST -H "$H" "$U/probe/hw/api/run?id=X2&confirm=1" | grep -q '"SKIP"' || fail X2-host-skip
curl -fs "$U/probe/hw/sysctl.txt" -o s.txt || fail sysctl.txt
grep -q $'^hw.ncpu\tint\t' s.txt || fail sysctl-content
grep -qE '^kern.(hostname|uuid)'$'\t''string'$'\t''<masked>' s.txt || fail masking
curl -fs "$U/probe/report.json" | python3 -c 'import json,sys; r=json.load(sys.stdin); h=r["hw"]; assert h["steps"]["H2"]["status"]=="PASS" and h["steps"]["X1"]["status"]=="NOT_RUN" and h["sources"], h["steps"].keys()' || fail report-hw
[ -s run-data/probe-hw/hw.json ] && [ -s run-data/probe-hw/H5.json ] || fail incremental-files
curl -fs "$U/probe/hw.js" | grep -q 'Собрать всё железо' || fail hw.js
echo "HW-API OK"
