#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""credits-check.py: every shipped asset (assets/**, except generated) has a line in CREDITS.md naming its path,
every photo in assets/bg/backgrounds.json has author, source URL and license and is mentioned in CREDITS.md with
its source URL; photos are JPEG <= 250 KB (plan §4.6), patterns are SVG without scripts and <= 8 KB. Exit 1 on
problems."""
import glob, json, os, re, sys

os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
credits = open('CREDITS.md', encoding='utf-8').read()
bad = []
files = [f for f in glob.glob('assets/**/*', recursive=True) if os.path.isfile(f) and not f.endswith('backgrounds.json')]
for f in files:
    d = os.path.dirname(f) + '/'
    if f not in credits and ('`%s*' % d) not in credits and ('`%s`' % d) not in credits:
        bad.append('%s: no CREDITS.md entry' % f)
man = json.load(open('assets/bg/backgrounds.json'))['backgrounds']
names = set()
for b in man:
    for k in ('name', 'file', 'author', 'source', 'license', 'title'):
        if not b.get(k):
            bad.append('%s: backgrounds.json lacks %s' % (b.get('name'), k))
    names.add(os.path.basename(b.get('file', '')))
    if b.get('source') and b['source'] not in credits:
        bad.append('%s: source URL %s missing in CREDITS.md' % (b['name'], b['source']))
    if b.get('author') and b['author'] not in credits:
        bad.append('%s: author missing in CREDITS.md' % b['name'])
    f = b.get('file', '')
    if not os.path.isfile(f):
        bad.append('%s: file missing' % f)
    else:
        data = open(f, 'rb').read()
        if data[:3] != b'\xff\xd8\xff':
            bad.append('%s: not a JPEG' % f)
        if len(data) > 250 * 1024:
            bad.append('%s: %d bytes > 250 KB' % (f, len(data)))
for f in glob.glob('assets/bg/*'):
    if f.endswith('.jpg') and os.path.basename(f) not in names:
        bad.append('%s: not in backgrounds.json' % f)
for f in glob.glob('assets/patterns/*.svg'):
    s = open(f, encoding='utf-8').read()
    if re.search(r'<script|\son\w+\s*=|href\s*=\s*["\']?(?!#)', s, re.I) or len(s) > 8192:
        bad.append('%s: unsafe or too big pattern' % f)
if bad:
    print('credits-check FAILED:\n  ' + '\n  '.join(bad))
    sys.exit(1)
print('credits-check OK: %d assets, %d photos' % (len(files), len(man)))
