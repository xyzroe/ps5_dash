#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# The home-screen shortcut must use libSceAppInstUtil only through run-time resolution (kernel_dynlib_*): no
# prototypes/calls of sceAppInstUtil* as linked symbols in the sources, and - if the ELF was built - no such import
# and no NEEDED libSceAppInstUtil (lesson of the Leonida 1.3.0 bisection).
set -uo pipefail
cd "$(dirname "$0")/.."
rc=0
# a linked use looks like `sceAppInstUtilX(` outside a string literal
bad="$(grep -nE '(^|[^"A-Za-z_])sceAppInstUtil[A-Za-z]*[[:space:]]*\(' src/ps5/*.c src/core/*.c 2>/dev/null | grep -v '/\*' || true)"
if [ -n "$bad" ]; then echo "ERROR linked sceAppInstUtil use:"; echo "$bad"; rc=1; fi
grep -q 'ps5_dsym(APPINST' src/ps5/shortcut.c || { echo "ERROR src/ps5/shortcut.c does not resolve via ps5_dsym"; rc=1; }
for elf in build/ps5-dash.elf; do
  [ -f "$elf" ] || continue
  NM="$(command -v llvm-nm-18 || command -v llvm-nm || command -v nm)"
  if "$NM" -D --undefined-only "$elf" 2>/dev/null | grep -q sceAppInstUtil; then echo "ERROR $elf imports sceAppInstUtil*"; rc=1; fi
  RE="$(command -v llvm-readelf-18 || command -v llvm-readelf || command -v readelf || true)"
  if [ -n "$RE" ] && "$RE" -d "$elf" 2>/dev/null | grep -q 'NEEDED.*AppInstUtil'; then echo "ERROR $elf NEEDED libSceAppInstUtil"; rc=1; fi
done
[ $rc = 0 ] && echo "SHORTCUT-DYNLIB OK"
exit $rc
