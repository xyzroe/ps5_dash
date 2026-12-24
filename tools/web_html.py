#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""web_html.py <index.html template> <dist dir>: writes <dist>/index.html with @JS@/@CSS@ replaced by the hashed
bundle names esbuild wrote into <dist>/assets (app-<hash>.js / .css); old bundles are removed first by the Makefile."""
import os, shutil, sys

tpl, dist = sys.argv[1], sys.argv[2]
names = os.listdir(os.path.join(dist, 'assets'))
js = [n for n in names if n.startswith('app-') and n.endswith('.js')]
css = [n for n in names if n.startswith('app-') and n.endswith('.css')]
if len(js) != 1 or len(css) != 1:
    sys.exit('web_html: expected one app-*.js and one app-*.css in %s/assets, got %s' % (dist, names))
html = open(tpl).read().replace('@JS@', js[0]).replace('@CSS@', css[0])
open(os.path.join(dist, 'index.html'), 'w').write(html)
# static files (logo, favicons) from web/public are copied as-is to the dist root
pub = os.path.join(os.path.dirname(os.path.abspath(tpl)), 'public')
if os.path.isdir(pub):
    for n in sorted(os.listdir(pub)):
        shutil.copyfile(os.path.join(pub, n), os.path.join(dist, n))
