#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Checks a GET /api/v1/state document (stdin or files) against docs/schemas/state.schema.json, with the small
# JSON Schema subset of hw_schema.py.   state_schema.py [file...]
import json, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hw_schema
from hw_schema import check
hw_schema.TYPES.setdefault("boolean", bool)

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'docs', 'schemas', 'state.schema.json')

def verify(text):
    d = json.loads(text); out = []
    check(d, json.load(open(root)), '$', out)
    return out

if __name__ == '__main__':
    texts = [open(f).read() for f in sys.argv[1:]] or [sys.stdin.read()]
    bad = [b for t in texts for b in verify(t)]
    if bad: print('\n'.join(bad)); sys.exit(1)
