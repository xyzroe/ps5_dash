#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Safety check before an ELF is handed out (after Transmission-PS5 scripts/check-imports.sh, GPL-3.0): the PS5
# loader fails or hangs on imports it does not know. Compares the dynamic imports of the ELFs with
# scripts/allowed-imports.txt (the console-verified list taken from Transmission-PS5). Exit 0 = no extra imports;
# also fails when the ELF has NEEDED libraries other than libkernel/libc/libpthread/libSceNet (sockets; the
# sceNet* imports are in the verified list) (system libs are loaded at run time).
#   scripts/check-imports.sh ELF...      NM=... overrides the nm tool, READELF=... the readelf tool
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
ALLOWED="$REPO/scripts/allowed-imports.txt"
[ -f "$ALLOWED" ] || { echo "ERROR: $ALLOWED not found" >&2; exit 2; }
if [ -z "${NM:-}" ]; then
  for c in llvm-nm-18 llvm-nm nm; do command -v "$c" >/dev/null 2>&1 && { NM="$c"; break; }; done
fi
READELF="${READELF:-$(command -v llvm-readelf-18 || command -v llvm-readelf || command -v readelf)}"
allowed="$(sort -u "$ALLOWED")"
rc=0
for elf in "$@"; do
  [ -f "$elf" ] || { echo "ERROR: $elf not found" >&2; rc=2; continue; }
  extra="$("$NM" -D --undefined-only "$elf" 2>/dev/null | awk '{print $NF}' | sed 's/@.*//' | sort -u | comm -13 <(printf '%s\n' "$allowed") -)"
  needed="$("$READELF" -d "$elf" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | grep -Ev '^lib(kernel(_sys|_web)?|c|pthread|SceLibcInternal|SceNet)\.(so|sprx)' || true)"
  if [ -z "$extra" ] && [ -z "$needed" ]; then echo "OK      $(basename "$elf"): no extra imports"
  else
    echo "ERROR   $(basename "$elf"):"
    [ -n "$extra" ] && printf '          extra import %s\n' $extra
    [ -n "$needed" ] && printf '          extra NEEDED %s\n' $needed
    rc=1
  fi
done
exit "$rc"
