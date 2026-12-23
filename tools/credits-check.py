#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""credits-check.py: every shipped asset (assets/**) has a line in CREDITS.md naming its path; patterns are SVG
without scripts, <= 8 KB, with an integer width/height on the root (pattern scaling). Built-in photos were removed
(docs/archive/M4-NOTES.md): any raster picture under assets/bg/ or assets/patterns/ and any photo credit left in CREDITS.md
fail the check. Exit 1 on problems."""
import glob, os, re, sys

os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
credits = open('CREDITS.md', encoding='utf-8').read()
bad = []
files = [f for f in glob.glob('assets/**/*', recursive=True) if os.path.isfile(f)]
for f in files:
    d = os.path.dirname(f) + '/'
    if f not in credits and ('`%s*' % d) not in credits and ('`%s`' % d) not in credits:
        bad.append('%s: no CREDITS.md entry' % f)
    if (f.startswith('assets/bg/') or f.startswith('assets/patterns/')) and not f.endswith('.svg'):
        bad.append('%s: built-in photos/raster backgrounds were removed' % f)
if re.search(r'assets/bg/|unsplash\.com|Built-in backgrounds.*photo', credits, re.I):
    bad.append('CREDITS.md: stale photo credits (assets/bg / Unsplash)')
patterns = glob.glob('assets/patterns/*.svg')
for f in patterns:
    s = open(f, encoding='utf-8').read()
    if re.search(r'<script|\son\w+\s*=|href\s*=\s*["\']?(?!#)', s, re.I) or len(s) > 8192:
        bad.append('%s: unsafe or too big pattern' % f)
    if not re.search(r'<svg\b[^>]*?\swidth="\d+"[^>]*?\sheight="\d+"', s):
        bad.append('%s: root <svg> needs integer width/height' % f)
if bad:
    print('credits-check FAILED:\n  ' + '\n  '.join(bad))
    sys.exit(1)
print('credits-check OK: %d assets, %d patterns, no photos' % (len(files), len(patterns)))
