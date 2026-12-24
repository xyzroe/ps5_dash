# SPDX-License-Identifier: GPL-3.0-or-later
# ps5-dash build.
#   make test           host unit tests (cc, no SDK) + web tests (needs `npm ci` in web/) + i18n check
#   make host           host builds: ./build/host/ps5-dash (dev server, data in ./run-data) and ps5-dash-probe
#   make web            web/dist (esbuild, target safari11): index.html + assets/app-<hash>.{js,css}
#   make elf            build/ps5-dash.elf + build/ps5-dash-probe.elf (needs PS5_PAYLOAD_SDK; use build/build.sh)
#   make check-imports  compare the ELFs' imports with scripts/allowed-imports.txt
# The ONLY place of the project URL (footer, GET state)
REPO_URL ?= https://github.com/xyzroe/ps5_dash
VERSION_STR ?= $(shell git describe --tags --always --dirty 2>/dev/null || echo 0.0.0-dev)
GEN   := build/gen
CORE  := src/core/json.c src/core/http.c src/core/log.c src/core/task.c src/core/netclient.c \
         src/core/report.c src/core/instance.c src/core/jsonp.c src/core/config.c src/core/health.c \
         src/core/registry.c src/core/sse.c src/core/static.c src/core/api.c \
         src/core/netif.c src/core/minire.c src/core/scan.c src/core/svcprobe.c src/core/discovery.c src/core/shortcut.c \
         src/core/pldmgr.c src/core/media.c src/core/fspick.c src/core/pstop.c src/core/life.c \
         src/core/hwdec.c src/core/hwstat.c src/core/hwstat_host.c
PROBE := src/probe/probe.c src/probe/hw_core.c src/probe/hw_sysctl.c src/probe/hw_sys.c src/probe/hw_sce.c src/probe/hw_nvme.c src/probe/hw_live.c src/probe/hw_live_ctl.c src/probe/hw_sce2.c src/core/hwsysctl.c $(GEN)/hw_js.c
ASSETS_C := $(GEN)/hello_html.c $(GEN)/probe_html.c $(GEN)/icon0_png.c $(GEN)/signatures_json.c $(GEN)/web_assets.c $(GEN)/media_builtin.c
ESBUILD ?= $(shell command -v esbuild 2>/dev/null || echo web/node_modules/.bin/esbuild)
WEB_SRC := $(wildcard web/src/*.ts web/src/*.css web/locales/*.json web/public/*) web/index.html
WARN  := -Wall -Wextra -Wno-unused-parameter
HOSTCC ?= cc
HOST_CFLAGS := -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g $(WARN) -pthread -DPS5DASH_REPO_URL='"$(REPO_URL)"'

.PHONY: all test test-c test-web host elf web check-imports clean
all: test

$(GEN)/hello_html.c: web/hello.html tools/embed.py
	@mkdir -p $(GEN); python3 tools/embed.py $< g_hello_html $@
$(GEN)/probe_html.c: web/probe/index.html tools/embed.py
	@mkdir -p $(GEN); python3 tools/embed.py $< g_probe_html $@
$(GEN)/hw_js.c: web/probe/hw.js tools/embed.py
	@mkdir -p $(GEN); python3 tools/embed.py $< g_hw_js $@
$(GEN)/icon0_png.c: assets/icon0.png tools/embed.py
	@mkdir -p $(GEN); python3 tools/embed.py $< g_icon0_png $@

$(GEN)/signatures_json.c: data/signatures.json tools/embed.py
	@mkdir -p $(GEN); python3 tools/embed.py $< g_signatures_json $@

# built-in backgrounds: the SVG patterns (always embedded; built-in photos were removed, docs/archive/M4-NOTES.md)
$(GEN)/media_builtin.c: tools/embed_media.py $(wildcard assets/patterns/*.svg)
	@mkdir -p $(GEN); python3 tools/embed_media.py $@

# ---- web UI (esbuild, no framework) ----
web/dist/index.html: $(WEB_SRC) tools/web_html.py
	rm -rf web/dist; mkdir -p web/dist/assets
	$(ESBUILD) web/src/main.ts --bundle --minify --target=safari11 --loader:.json=json --charset=utf8 \
	  --legal-comments=none --external:/logo.svg --entry-names=app-[hash] --outdir=web/dist/assets --log-level=warning
	python3 tools/web_html.py web/index.html web/dist
web: web/dist/index.html
$(GEN)/web_assets.c: web/dist/index.html tools/embed_web.py
	@mkdir -p $(GEN); python3 tools/embed_web.py web/dist $@

# ---- host ----
build/host/test_core: tests/test_core.c $(CORE) $(PROBE) src/core/platform_host.c $(ASSETS_C) src/core/*.h src/core/*.inc src/probe/*.h
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -o $@ tests/test_core.c $(CORE) $(PROBE) src/core/platform_host.c $(ASSETS_C)
build/host/test_hw2: tests/test_hw2.c $(CORE) $(PROBE) src/core/platform_host.c $(ASSETS_C) src/core/*.h src/probe/*.h
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -o $@ tests/test_hw2.c $(CORE) $(PROBE) src/core/platform_host.c $(ASSETS_C)
build/host/test_hw: tests/test_hw.c $(CORE) $(PROBE) src/core/platform_host.c $(ASSETS_C) src/core/*.h src/probe/*.h
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -o $@ tests/test_hw.c $(CORE) $(PROBE) src/core/platform_host.c $(ASSETS_C)
build/host/test_m1: tests/test_m1.c $(CORE) src/core/platform_host.c $(ASSETS_C) src/core/*.h src/core/*.inc
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -o $@ tests/test_m1.c $(CORE) src/core/platform_host.c $(ASSETS_C)
build/host/test_m2: tests/test_m2.c $(CORE) src/core/platform_host.c $(ASSETS_C) src/core/*.h
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -o $@ tests/test_m2.c $(CORE) src/core/platform_host.c $(ASSETS_C)
build/host/test_m4: tests/test_m4.c $(CORE) src/core/platform_host.c $(ASSETS_C) src/core/*.h
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -o $@ tests/test_m4.c $(CORE) src/core/platform_host.c $(ASSETS_C)
build/host/test_ui2: tests/test_ui2.c $(CORE) src/core/platform_host.c $(ASSETS_C) src/core/*.h
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -o $@ tests/test_ui2.c $(CORE) src/core/platform_host.c $(ASSETS_C)
build/host/test_life: tests/test_life.c $(CORE) src/core/platform_host.c $(ASSETS_C) src/core/*.h
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -o $@ tests/test_life.c $(CORE) src/core/platform_host.c $(ASSETS_C)
build/host/test_hwstat: tests/test_hwstat.c $(CORE) src/core/platform_host.c $(ASSETS_C) src/core/*.h src/core/*.inc
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -o $@ tests/test_hwstat.c $(CORE) src/core/platform_host.c $(ASSETS_C)
build/host/ps5-dash: src/main.c $(CORE) src/core/platform_host.c $(ASSETS_C) src/core/*.h src/core/*.inc
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -DPS5DASH_VERSION='"$(VERSION_STR)"' -o $@ src/main.c $(CORE) src/core/platform_host.c $(ASSETS_C)
build/host/ps5-dash-probe: src/main.c $(CORE) $(PROBE) src/core/platform_host.c $(ASSETS_C) src/core/*.h src/core/*.inc
	@mkdir -p build/host
	$(HOSTCC) $(HOST_CFLAGS) -DPS5DASH_PROBE -DPS5DASH_VERSION='"$(VERSION_STR)"' -o $@ src/main.c $(CORE) $(PROBE) src/core/platform_host.c $(ASSETS_C)
test-c: build/host/test_core build/host/test_hw build/host/test_hw2 build/host/test_m1 build/host/test_m2 build/host/test_m4 build/host/test_ui2 build/host/test_life build/host/test_hwstat build/host/ps5-dash-probe build/host/ps5-dash
	./build/host/test_core
	./build/host/test_hw
	./build/host/test_hw2
	./build/host/test_m1
	./build/host/test_m2
	./build/host/test_m4
	./build/host/test_ui2
	./build/host/test_life
	./build/host/test_hwstat
	tests/check-shortcut-dynlib.sh
	tests/m2-api.sh build/host/ps5-dash
	tests/smoke.sh build/host/ps5-dash-probe
	tests/hw-api.sh build/host/ps5-dash-probe
	tests/m1-api.sh build/host/ps5-dash
	tests/m4-api.sh build/host/ps5-dash
	tests/ui2-api.sh build/host/ps5-dash
	tests/ux3-api.sh build/host/ps5-dash
	tests/life-api.sh build/host/ps5-dash
	tests/hwstat-api.sh build/host/ps5-dash
	tests/ux4-api.sh build/host/ps5-dash
	python3 tools/credits-check.py
	tests/instance.sh build/host/ps5-dash build/host/ps5-dash-probe
test-web:
	cd web && npx tsc --noEmit -p . && node --test --test-force-exit --test-timeout=30000 test/*.test.mjs
	node tools/i18n-check.mjs web
	node --test tests/*.test.mjs
test: test-c test-web
host: build/host/ps5-dash build/host/ps5-dash-probe

# ---- PS5 (payload SDK) ----
ifdef PS5_PAYLOAD_SDK
include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
PS5_CFLAGS := -std=c11 -O2 $(WARN) -DPS5DASH_VERSION='"$(VERSION_STR)"' -DPS5DASH_REPO_URL='"$(REPO_URL)"'
PS5_SRC := src/main.c $(CORE) src/ps5/platform_ps5.c src/ps5/shortcut.c src/ps5/hwstat_ps5.c src/core/hwsysctl.c $(ASSETS_C)
build/ps5-dash.elf: $(PS5_SRC) src/core/*.h src/core/*.inc
	$(CC) $(PS5_CFLAGS) -o $@ $(PS5_SRC) -lpthread
build/ps5-dash-probe.elf: $(PS5_SRC) $(PROBE) src/core/*.h src/core/*.inc src/probe/*.h
	$(CC) $(PS5_CFLAGS) -DPS5DASH_PROBE -o $@ $(PS5_SRC) $(filter-out $(PS5_SRC),$(PROBE)) -lpthread
elf: build/ps5-dash.elf build/ps5-dash-probe.elf
else
elf:
	@echo "PS5_PAYLOAD_SDK is not set: run build/build.sh (Docker)"; exit 1
endif

check-imports:
	scripts/check-imports.sh build/ps5-dash.elf build/ps5-dash-probe.elf

clean:
	rm -rf build/gen build/host build/*.elf web/dist
