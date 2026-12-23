#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# ux4 end-to-end on the host server: one model for all tiles (no "pin"). An old config with pinned tiles is loaded
# without losses; a found service has its Payload Manager icon and launch/stop at once; edits keep only the changed
# fields (the name never changes by itself); hide / bring back; delete; PUT layout; nothing about pin, response time
# or updates in the API.   tests/ux4-api.sh build/host/ps5-dash
set -euo pipefail
BIN="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PORT=$((35500 + RANDOM % 2000)); PMPORT=$((PORT + 2100)); OWN=$((PORT + 2101)); UNK=$((PORT + 2102)); SVC=9797
DIR="$(mktemp -d)"; cd "$DIR"
PIDS=""
cleanup() { for p in $PIDS; do kill "$p" 2>/dev/null || true; done; }
trap cleanup EXIT
fail() { echo "UX4-API FAIL: $*"; tail -20 run-data/log/ps5-dash.log 2>/dev/null; exit 1; }
U="http://127.0.0.1:$PORT"; H='X-PS5Dash-Request: 1'
code() { curl -s -o /dev/null -w '%{http_code}' "$@"; }
st() { curl -fs "$U/api/v1/state" | python3 -c "import json,sys; d=json.load(sys.stdin); T={t['id']:t for t in d['tiles']}; print(eval(sys.argv[1]))" "$1"; }
cfg() { python3 -c "import json,sys; d=json.load(open('run-data/config.json')); C={t['id']:t for t in d['tiles']}; print(eval(sys.argv[1]))" "$1"; }
waitfor() { for i in $(seq 150); do [ "$(eval "$2" 2>/dev/null)" = "$3" ] && return 0; sleep 0.1; done; fail "$1: wanted $3 got $(eval "$2")"; }
patch() { curl -fs -X PATCH -H "$H" --data "$2" "$U/api/v1/tiles/$1" >/dev/null; }
IP=$(python3 - <<'P'
import socket
s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
try: s.connect(('192.0.2.1',9)); print(s.getsockname()[0])
except OSError: print('')
P
)
[ -n "$IP" ] || { echo "UX4-API SKIP: no network interface"; exit 0; }
python3 -c "import socket,sys; s=socket.socket(); s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1); s.bind(('',$SVC))" 2>/dev/null || { echo "UX4-API SKIP: port $SVC is busy"; exit 0; }

mkdir -p run-data
NOW=$(date +%s)
# config of the previous build: pinned found services, one pinned unknown port, a hidden tile, the removed settings
cat > run-data/config.json <<J
{"schema_version":2,"rev":5,"next_id":3,"settings":{"theme":"light","show_unknown":true,"scan":{"extra_ports":[$UNK,$OWN],"exclude_ports":[]}},
 "groups":[{"id":"g1","name":{"en":"Media"},"order":0,"collapsed":false}],
 "tiles":[
  {"id":"sig:transmission","signatureId":"transmission","name":null,"url":"","icon":null,"check":{"type":"http","port":9091,"path":"/","expect":[]},"pm_id":null,"pinned":true,"hidden":false,"order":0,"groupId":"g1"},
  {"id":"man:u1","signatureId":null,"name":{"en":"Service :$OWN","ru":"Service (ru) :$OWN"},"url":"http://{host}:$OWN/","icon":"glyph:save","check":{"type":"http","port":$OWN,"path":"/","expect":[]},"pm_id":null,"pinned":true,"hidden":false,"order":1,"groupId":null},
  {"id":"man:u2","signatureId":null,"name":{"en":"Secret"},"url":"http://{host}:7/","icon":null,"check":{"type":"none","port":7,"path":"/"},"pm_id":null,"pinned":false,"hidden":true,"order":2,"groupId":null}]}
J
cat > scen.json <<J
{"info":{"version":"0.6.5","api":1,"enabled":true},
 "status":{"homescreenmanager":{"installed":true,"slots":[{"slot":"repo/homescreenmanager@1","kind":"repo"}]},
           "transmission-ps5":{"installed":true,"slots":[{"slot":"repo/transmission-ps5@1","kind":"repo"}]}},
 "catalog":{"sources":[{"id":"default","icons_revision":"r1","payloads":[{"id":"homescreenmanager","name":"HSM","icon_key":"k1"}]}]},
 "icons":{"default":{"k1":"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg=="}}}
J
mkdir -p www
python3 -m http.server --bind "$IP" --directory www $SVC >/dev/null 2>&1 & SVCPID=$!; PIDS="$PIDS $SVCPID"
python3 -m http.server --bind "$IP" --directory www $OWN >/dev/null 2>&1 & PIDS="$PIDS $!"
python3 - "$IP" $UNK <<'P' & PIDS="$PIDS $!"
import socket,sys
s=socket.socket(); s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1); s.bind((sys.argv[1],int(sys.argv[2]))); s.listen(16)
while True:
    c,_=s.accept(); c.sendall(b'hello from an unknown service\r\n'); c.close()
P
python3 "$ROOT/tests/mock_pm.py" "$IP" $PMPORT scen.json & PIDS="$PIDS $!"
for p in $SVC $OWN $PMPORT; do for i in $(seq 100); do curl -s -o /dev/null "http://$IP:$p/" && break; sleep 0.1; done; done
sleep 300 & VICTIM=$!; PIDS="$PIDS $VICTIM"
PS5DASH_PORT=$PORT PS5DASH_PM_PORT=$PMPORT PS5DASH_PM_INFO_S=1 PS5DASH_TEST_PROCS="$VICTIM:HomeScreenManager" "$BIN" 2>>stderr.txt & PIDS="$PIDS $!"
for i in $(seq 50); do curl -fs "$U/api/v1/info" >/dev/null 2>&1 && break; sleep 0.1; done

# ---- old config: pinned tiles are ordinary tiles, nothing is lost ----
[ "$(st '[i for i in ("sig:transmission","man:u1","man:u2") if i in T]')" = "['sig:transmission', 'man:u1', 'man:u2']" ] || fail migrate-ids
[ "$(st 'T["man:u1"]["name"]["en"]+T["man:u1"]["icon"]+T["man:u1"]["kind"]')" = "Service :${OWN}glyph:savemanual" ] || fail migrate-own
[ "$(st 'T["sig:transmission"]["kind"],T["sig:transmission"]["groupId"],T["sig:transmission"]["name"]["en"]')" = "('service', 'g1', 'Transmission')" ] || fail migrate-sig
[ "$(st 'T["man:u2"]["hidden"],d["settings"]["theme"],len(d["notices"])')" = "(True, 'light', 0)" ] || fail migrate-rest

# ---- a found service: icon, launch/stop at once, without any step before ----
HSM=sig:home-screen-manager
waitfor found "st '\"$HSM\" in T and \"unk:$UNK\" in T'" True
waitfor found-online "st 'T[\"$HSM\"][\"state\"]'" online
waitfor found-stop "st 'T[\"$HSM\"][\"actions\"]'" "{'open': True, 'launch': False, 'stop': True, 'hide': True, 'delete': False}"
waitfor found-icon "st 'str(T[\"$HSM\"][\"pm_icon\"]).startswith(\"/icon/pm/\")'" True
[ "$(cfg "'$HSM' in C")" = False ] || fail found-not-in-config
# recog4: an unknown service is named from its reply (banner here); nothing is stored in config.json
[ "$(st "T['unk:$UNK']['kind'],(T['unk:$UNK']['name'] or {}).get('en'),T['unk:$UNK']['hidden'],T['unk:$UNK']['actions']['hide']")" = "('unknown', 'hello from an unknown service', False, True)" ] || fail unknown-tile
waitfor migrated-launch "st 'T[\"sig:transmission\"][\"actions\"][\"launch\"]'" True
[ "$(st 'T["man:u1"]["actions"]["delete"],T["man:u1"]["actions"]["hide"],T["man:u1"]["actions"]["stop"]')" = "(True, False, False)" ] || fail own-actions

# ---- nothing about pin, response time, updates ----
curl -fs "$U/api/v1/state" > state.json
grep -qiE '"(rtt[a-z]*|pinned|pin|unpin|update[a-z_]*|show_unknown|source|new_version|checked_at)":' state.json && fail "old fields: $(grep -oiE '"(rtt[a-z]*|pinned|pin|unpin|update[a-z_]*|show_unknown|source|checked_at)":' state.json | sort -u | tr '\n' ' ')"
[ "$(st 'sorted(d["pldmgr"])')" = "['available', 'checked', 'error', 'tasks']" ] || fail pldmgr-fields
[ "$(code -X POST -H "$H" "$U/api/v1/discovered/unk%3A$UNK/pin")" = 404 ] || fail pin-gone

# ---- edits store only what was changed; the name stays ----
N0=$(st "T['$HSM']['name']")
patch "$HSM" '{"icon":"glyph:film"}' || fail patch-found
[ "$(st "T['$HSM']['name']")" = "$N0" ] || fail name-changed
[ "$(cfg "C['$HSM']['name'],C['$HSM']['url'],C['$HSM']['check'],C['$HSM']['icon']")" = "(None, '', None, 'glyph:film')" ] || fail override-minimal
[ "$(st "T['$HSM']['edited'],T['$HSM']['state'],T['$HSM']['check']['port'],'pinned' in T['$HSM']")" = "(True, 'online', $SVC, False)" ] || fail edited-tile
patch "unk:$UNK" "{\"url\":\"http://{host}:$UNK/x\",\"check\":{\"type\":\"http\",\"port\":$UNK,\"path\":\"/x\"}}" || fail patch-unknown
[ "$(st "(T['unk:$UNK']['name'] or {}).get('en'),T['unk:$UNK']['kind'],T['unk:$UNK']['url']")" = "('hello from an unknown service', 'unknown', 'http://{host}:$UNK/x')" ] || fail unknown-name-stays
patch "unk:$UNK" '{"name":{"en":"My tool"}}' || fail name-unknown
[ "$(st "T['unk:$UNK']['name']['en'],T['unk:$UNK']['kind']")" = "('My tool', 'service')" ] || fail named-leaves-the-group
[ "$(code -X DELETE -H "$H" "$U/api/v1/tiles/unk:$UNK")" = 200 ] || fail reset-edits
[ "$(st "(T['unk:$UNK']['name'] or {}).get('en'),T['unk:$UNK']['edited']")" = "('hello from an unknown service', False)" ] || fail back-to-found
patch nope '{"hidden":true}' && fail patch-missing
[ "$(code -X PATCH -H "$H" --data '{"hidden":true}' "$U/api/v1/tiles/unk:1")" = 404 ] || fail patch-404

# ---- hide / bring back; a restart keeps it ----
patch "$HSM" '{"hidden":true}'; patch "unk:$UNK" '{"hidden":true}'
[ "$(st "T['$HSM']['hidden'],T['unk:$UNK']['hidden'],[t['id'] for t in d['tiles']].count('$HSM')")" = "(True, True, 1)" ] || fail hidden
curl -fs -X POST -H "$H" --data '{"mode":"quick"}' "$U/api/v1/scan" >/dev/null; sleep 0.3
waitfor scan-idle "st 'd[\"scan\"][\"status\"]'" idle
[ "$(st "T['$HSM']['hidden'],T['unk:$UNK']['hidden']")" = "(True, True)" ] || fail hidden-after-scan
[ "$(cfg "C['unk:$UNK']['hidden'],C['unk:$UNK']['name'],C['unk:$UNK']['check']")" = "(True, None, None)" ] || fail hidden-stored
patch "$HSM" '{"hidden":false}'; patch "unk:$UNK" '{"hidden":false}'
[ "$(st "T['$HSM']['hidden'],T['$HSM']['icon'],T['unk:$UNK']['hidden'],T['unk:$UNK']['kind']")" = "(False, 'glyph:film', False, 'unknown')" ] || fail unhidden

# ---- layout: found and own tiles alike, group list ----
R=$(curl -s -X PUT -H "$H" --data "{\"groups\":[{\"id\":\"g2\",\"name\":{\"en\":\"Tools\"},\"order\":0}],\"tiles\":[{\"id\":\"$HSM\",\"order\":0,\"groupId\":\"g2\"},{\"id\":\"man:u1\",\"order\":1,\"groupId\":null},{\"id\":\"gone\",\"order\":2,\"groupId\":null}]}" "$U/api/v1/layout")
echo "$R" | grep -q '"ok":true' || fail "layout $R"
[ "$(st "T['$HSM']['groupId'],T['$HSM']['order'],T['man:u1']['order'],T['sig:transmission']['groupId'],[g['id'] for g in d['groups']]")" = "('g2', 0, 1, None, ['g2'])" ] || fail layout-applied
[ "$(code -X PUT -H "$H" --data '{"tiles":[{"id":"man:u1","order":-1}]}' "$U/api/v1/layout")" = 422 ] || fail layout-422
[ "$(code -X PUT --data '{"tiles":[]}' "$U/api/v1/layout")" = 403 ] || fail layout-csrf

# ---- stop, then launch is offered; a tile with only a place disappears with its service ----
# life4: the stop waits until the port closes; the test web server stands in for the payload's port, so it goes
# away together with the victim process
( code -X POST -H "$H" "$U/api/v1/tiles/$HSM/stop" > stop.code ) & STOPPER=$!
for i in $(seq 100); do kill -0 $VICTIM 2>/dev/null || break; sleep 0.1; done
kill -0 $VICTIM 2>/dev/null && fail victim-alive
kill $SVCPID; wait $STOPPER
[ "$(cat stop.code)" = 200 ] || fail "stop-found $(cat stop.code)"
waitfor offline "st 'T[\"$HSM\"][\"state\"],T[\"$HSM\"][\"actions\"][\"launch\"],T[\"$HSM\"][\"actions\"][\"stop\"]'" "('offline', True, False)"
[ "$(code -X POST -H "$H" "$U/api/v1/tiles/$HSM/launch")" = 202 ] || fail launch-found
# ---- delete an own tile; the port is then found like any other ----
[ "$(code -X DELETE -H "$H" "$U/api/v1/tiles/man:u1")" = 200 ] || fail delete-own
[ "$(st '"man:u1" in T')" = False ] || fail deleted
# ---- "reset tiles" of the UI: an empty tile list ----
curl -fs "$U/api/v1/config" | python3 -c "import json,sys; d=json.load(sys.stdin); d['tiles']=[]; print(json.dumps(d))" > c.json
[ "$(code -X PUT -H "$H" --data-binary @c.json "$U/api/v1/config")" = 200 ] || fail reset-tiles
[ "$(st "'$HSM' in T and T['$HSM']['icon']!='glyph:film' and not any(t['edited'] or t['hidden'] for t in d['tiles'])")" = True ] || fail reset-tiles-found
curl -fs "$U/api/v1/state" | python3 "$ROOT/tests/state_schema.py" || fail "state schema"
echo "UX4-API OK"
