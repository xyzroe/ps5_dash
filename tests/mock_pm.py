#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Mock Payload Manager API (PAYLOAD_API.md, level 1) for tests and the web dev server.
  mock_pm.py <bind-ip> <port> <scenario.json> [log.jsonl]
The scenario file is re-read on every request, so a test changes behaviour by rewriting it:
  {"down": false,                      # true: close the connection without answering
   "info": {"version": "0.6.5", "api": 1, "enabled": true},
   "status": {"<id>": {"installed": true, "slots": [...]}},     # missing id -> installed:false
   "delay": {"launch": 3, "status": 0},                           # seconds
   "fail": {"launch:<id>": "busy"},
   "catalog": {"sources": [{"id": "default", "payloads": [{"id": "ftpsrv", "name": "FTP", "icon_key": "k1"}]}]},
   "icons": {"default": {"k1": "data:image/png;base64,..."}}}   # PM's UI routes /repository_payloads, /repository_icons
Like the real PM it rejects POSTs without X-PLDMGR-Request: 1 or with a foreign Origin/Referer, and answers
api_disabled (403) for everything except info when enabled is false. Every request is appended to the log."""
import json, sys, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

HTTP = {"bad_request": 400, "forbidden": 403, "api_disabled": 403, "not_found": 404, "not_installed": 404,
        "not_in_catalog": 404, "method_not_allowed": 405, "ambiguous_slot": 409, "busy": 409, "local_slot": 409,
        "source_removed": 409, "not_allowed": 409, "download_failed": 502, "launch_failed": 500, "internal_error": 500}
BIND, PORT, SCEN = sys.argv[1], int(sys.argv[2]), sys.argv[3]
LOG = sys.argv[4] if len(sys.argv) > 4 else None

def scen():
    try:
        return json.load(open(SCEN))
    except Exception:
        return {}

class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a):
        pass
    def reply(self, code, obj):
        b = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(b)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(b)
    def err(self, code):
        self.reply(HTTP.get(code, 500), {"ok": False, "error": code, "message": code})
    def handle_any(self, method):
        s = scen()
        u = urlparse(self.path); q = {k: v[0] for k, v in parse_qs(u.query).items()}
        if LOG:
            with open(LOG, "a") as f:
                f.write(json.dumps({"m": method, "path": self.path, "host": self.headers.get("Host"),
                                    "xreq": self.headers.get("X-PLDMGR-Request"), "origin": self.headers.get("Origin"),
                                    "client": self.client_address[0]}) + "\n")
        if s.get("down"):
            self.close_connection = True
            return
        info = s.get("info", {"version": "0.6.5", "api": 1, "enabled": True})
        if u.path == "/repository_payloads" and method == "GET":
            return self.reply(200, s.get("catalog", {"sources": []}))
        if u.path == "/repository_icons" and method == "GET":
            ic = s.get("icons", {}).get(q.get("source", ""))
            return self.reply(200, {"icons": ic}) if ic is not None else self.reply(404, {"icons": {}})
        ep = u.path[len("/api/v1/"):] if u.path.startswith("/api/v1/") else None
        if ep == "info":
            return self.reply(200, dict(ok=True, **info)) if method == "GET" else self.err("method_not_allowed")
        if ep not in ("status", "launch"):
            return self.err("not_found")
        if method == "POST":
            host = self.headers.get("Host", "")
            o = self.headers.get("Origin") or self.headers.get("Referer")
            if self.headers.get("X-PLDMGR-Request") != "1" or (o and host not in o):
                return self.err("forbidden")
        if not info.get("enabled", True):
            return self.err("api_disabled")
        if (ep == "status") != (method == "GET"):
            return self.err("method_not_allowed")
        pid = q.get("id") or ""
        if "slot" in q:
            pid = q["slot"].split("/")[-1].split("@")[0]
        if not pid:
            return self.err("bad_request")
        time.sleep(float(s.get("delay", {}).get(ep, 0)))
        st = s.get("status", {}).get(pid)
        if ep == "status":
            if not st:
                return self.reply(200, {"ok": True, "id": pid, "installed": False, "slots": []})
            return self.reply(200, dict(ok=True, id=pid, **st))
        f = s.get("fail", {}).get(ep + ":" + pid)
        if f:
            return self.err(f)
        if not st or not st.get("installed"):
            return self.err("not_installed")
        slots = st.get("slots", [])
        if "slot" not in q and len(slots) > 1:
            return self.err("ambiguous_slot")
        sl = next((x for x in slots if x["slot"] == q.get("slot")), slots[0] if slots else {"slot": "local/" + pid})
        return self.reply(200, {"ok": True, "slot": sl["slot"], "version": sl.get("installed_version", "")})
    def do_GET(self):
        self.handle_any("GET")
    def do_POST(self):
        self.handle_any("POST")

ThreadingHTTPServer.daemon_threads = True
ThreadingHTTPServer((BIND, PORT), H).serve_forever()
