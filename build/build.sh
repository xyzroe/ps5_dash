#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build the PS5 ELFs from this checkout in the build container (based on leonida-enhanced-edition/build/build.sh).
#   build/build.sh        image (first run or after build/Dockerfile changed), then `make clean elf check-imports`
# The image tag is a hash of build/Dockerfile. PS5DASH_IMAGE=<image> overrides it. Checkout mounted at /src.
# PS5DASH_VERSION=<x> overrides the version string (release workflow).
# Output: build/ps5-dash.elf, build/ps5-dash-probe.elf (+ sha256 printed).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DF_HASH="$( (sha256sum "$ROOT/build/Dockerfile" 2>/dev/null || shasum -a 256 "$ROOT/build/Dockerfile") | cut -c1-12)"
IMAGE="${PS5DASH_IMAGE:-ps5-dash-build:df-$DF_HASH}"
if [ -z "${PS5DASH_IMAGE:-}" ] && ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  docker build -t "$IMAGE" "$ROOT/build"
fi
VER="${PS5DASH_VERSION:-$(git -C "$ROOT" describe --tags --always --dirty 2>/dev/null || echo 0.0.0-dev)}"
docker run --rm --name "ps5-dash-build-$$" -v "$ROOT:/src" -w /src "$IMAGE" bash -euo pipefail -c "
  git config --global --add safe.directory /src >/dev/null 2>&1 || true
  make clean >/dev/null && make elf VERSION_STR='$VER'
  NM=\$PS5_PAYLOAD_SDK/bin/prospero-nm make check-imports
  sha256sum build/ps5-dash.elf build/ps5-dash-probe.elf; ls -l build/*.elf"
