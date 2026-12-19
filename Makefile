# SPDX-License-Identifier: GPL-3.0-or-later
# ps5-dash build.
#   make test           host unit tests (cc, no SDK)
#   make host           host build of the probe server (dev: ./build/host/ps5-dash-probe, port 10000)
#   make elf            build/ps5-dash.elf + build/ps5-dash-probe.elf (needs PS5_PAYLOAD_SDK; use build/build.sh)
#   make check-imports  compare the ELFs' imports with scripts/allowed-imports.txt
VERSION_STR ?= $(shell git describe --tags --always --dirty 2>/dev/null || echo 0.0.0-dev)
GEN   := build/gen
CORE  := src/core/json.c src/core/http.c src/core/log.c src/core/task.c src/core/netclient.c \
         src/core/report.c src/core/instance.c
PROBE := src/probe/probe.c
ASSETS_C := $(GEN)/hello_html.c $(GEN)/probe_html.c $(GEN)/icon0_png.c
WARN  := -Wall -Wextra -Wno-unused-parameter
HOSTCC ?= cc
HOST_CFLAGS := -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g $(WARN) -pthread

.PHONY: all test host elf check-imports clean
all: test

$(GEN)/hello_html.c: web/hello.html tools/embed.py
	@mkdir -p $(GEN); python3 tools/embed.py $< g_hello_html $@
$(GEN)/probe_html.c: web/probe/index.html tools/embed.py
	@mkdir -p $(GEN); python3 tools/embed.py $< g_probe_html $@
$(GEN)/icon0_png.c: assets/icon0.png tools/embed.py
	@mkdir -p $(GEN); python3 tools/embed.py $< g_icon0_png $@

# ---- host ----
build/host/test_core: tests/test_core.c $(CORE) $(PROBE) src/core/platform_host.c $(ASSETS_C) src/core/*.h src/probe/*.h
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -o $@ tests/test_core.c $(CORE) $(PROBE) src/core/platform_host.c $(ASSETS_C)
build/host/ps5-dash-probe: src/main.c $(CORE) $(PROBE) src/core/platform_host.c $(ASSETS_C) src/core/*.h
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -DPS5DASH_PROBE -DPS5DASH_VERSION='"$(VERSION_STR)"' -o $@ src/main.c $(CORE) $(PROBE) src/core/platform_host.c $(ASSETS_C)
test: build/host/test_core build/host/ps5-dash-probe
	./build/host/test_core
	tests/smoke.sh build/host/ps5-dash-probe
host: build/host/ps5-dash-probe

# ---- PS5 (payload SDK) ----
ifdef PS5_PAYLOAD_SDK
include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
PS5_CFLAGS := -std=c11 -O2 $(WARN) -DPS5DASH_VERSION='"$(VERSION_STR)"'
PS5_SRC := src/main.c $(CORE) src/ps5/platform_ps5.c $(ASSETS_C)
build/ps5-dash.elf: $(PS5_SRC) src/core/*.h
	$(CC) $(PS5_CFLAGS) -o $@ $(PS5_SRC) -lpthread
build/ps5-dash-probe.elf: $(PS5_SRC) $(PROBE) src/core/*.h src/probe/*.h
	$(CC) $(PS5_CFLAGS) -DPS5DASH_PROBE -o $@ $(PS5_SRC) $(PROBE) -lpthread
elf: build/ps5-dash.elf build/ps5-dash-probe.elf
else
elf:
	@echo "PS5_PAYLOAD_SDK is not set: run build/build.sh (Docker)"; exit 1
endif

check-imports:
	scripts/check-imports.sh build/ps5-dash.elf build/ps5-dash-probe.elf

clean:
	rm -rf build/gen build/host build/*.elf
