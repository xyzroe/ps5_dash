#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Checks a GET /api/v1/hw document (stdin or files) against docs/schemas/hw.schema.json (the few JSON Schema keywords
# it uses) and that nothing in it looks like an identifier.   hw_schema.py [--partial] [file...]
import json, os, re, sys

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'docs', 'schemas', 'hw.schema.json')
TYPES = {'object': dict, 'array': list, 'string': str, 'null': type(None)}

def is_type(v, t):
    num = isinstance(v, (int, float)) and not isinstance(v, bool)
    return num if t == 'number' else num and v == int(v) if t == 'integer' else isinstance(v, TYPES[t])

def check(v, s, at, out):
    t = s.get('type')
    if t and not any(is_type(v, x) for x in (t if isinstance(t, list) else [t])): out.append(f'{at}: type'); return
    if 'const' in s and v != s['const']: out.append(f'{at}: const')
    if 'enum' in s and v not in s['enum']: out.append(f'{at}: {v!r} not in enum')
    if isinstance(v, str) and 'pattern' in s and not re.search(s['pattern'], v): out.append(f'{at}: {v!r} pattern')
    if is_type(v, 'number') and not s.get('minimum', v) <= v <= s.get('maximum', v): out.append(f'{at}: {v} out of range')
    if isinstance(v, list):
        if not s.get('minItems', 0) <= len(v) <= s.get('maxItems', len(v)): out.append(f'{at}: {len(v)} items')
        for i, x in enumerate(v): check(x, s.get('items', {}), f'{at}[{i}]', out)
    if isinstance(v, dict):
        out += [f'{at}: no {k}' for k in s.get('required', []) if k not in v]
        for k, x in v.items():
            if k in s.get('properties', {}): check(x, s['properties'][k], f'{at}.{k}', out)
            elif s.get('additionalProperties') is False: out.append(f'{at}: unexpected {k}')
        if 'if' in s:
            miss = []; check(v, s['if'], at, miss)
            if not miss: check(v, s.get('then', {}), at, out)

BAD = [r'(?i)serial|psid|idps|\bmac\b|ident|hostname|uuid|label|socid', r'(?i)\b[0-9a-f]{2}(:[0-9a-f]{2}){5}\b',
       r'\b\d{1,3}(\.\d{1,3}){3}\b', r'(?i)\b[0-9a-f]{16,}\b', r'/mnt|/user|/dev']

def verify(text, partial=False):
    d = json.loads(text); out = []
    check(d, json.load(open(root)), '$', out)
    groups = {'temps', 'cooling', 'power', 'clocks', 'cpu', 'memory', 'storage', 'game', 'system'}
    if not partial and set(d['groups']) != groups: out.append('groups: ' + ','.join(sorted(d['groups'])))
    out += [f'looks like an identifier: {p}' for p in BAD if re.search(p, text)]
    if len(text) > 4096: out.append(f'{len(text)} bytes > 4096')
    return out

if __name__ == '__main__':
    args = sys.argv[1:]; partial = '--partial' in args
    bad = verify(sys.stdin.read(), partial)
    if bad: print('\n'.join(bad)); sys.exit(1)
