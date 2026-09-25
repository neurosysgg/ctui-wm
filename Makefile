CC = cc
# ctui is a git submodule (changes go to ctui's own repo first, see CLAUDE.md)
CTUI_DIR = ctui
ifeq ($(wildcard $(CTUI_DIR)/src/ctui.h),)
$(error $(CTUI_DIR)/ is empty: run `git submodule update --init`)
endif
CFLAGS = -Wall -Wextra -std=c11 -I$(CTUI_DIR)/src -Isrc -Igen -g
# -rdynamic: plugins (src/plugin.h) use ctui and ctui-wm from the binary
LDLIBS = -lm -lwayland-client -rdynamic

# the lock plugin (plugins/lock/): freetype/fontconfig/xkbcommon draw its
# text and read its keys, PAM checks its password. Only it links them.
LOCK_PKGS = freetype2 fontconfig xkbcommon
LOCK_CFLAGS = -Iplugins/lock $(shell pkg-config --cflags $(LOCK_PKGS))
LOCK_LIBS = -lpam $(shell pkg-config --libs $(LOCK_PKGS))

# the visualizer plugin (plugins/viz/): PipeWire for its audio, c-µdsp
# (a submodule like ctui, ASCII name; changes go to ../c-µdsp first) for
# the FFT and the rest. Only it links them.
UDSP_DIR = c-udsp
ifeq ($(wildcard $(UDSP_DIR)/src/fft.h),)
$(error $(UDSP_DIR)/ is empty: run `git submodule update --init`)
endif
VIZ_PKGS = libpipewire-0.3
VIZ_CFLAGS = -Iplugins/viz -I$(UDSP_DIR)/src $(shell pkg-config --cflags $(VIZ_PKGS))
VIZ_LIBS = $(shell pkg-config --libs $(VIZ_PKGS))
UDSP_SRC = $(wildcard $(UDSP_DIR)/src/*.c)
UDSP_HDR = $(wildcard $(UDSP_DIR)/src/*.h)

# sd-bus: libsystemd, or `make BUS=basu` for basu (sd-bus without systemd,
# src/bus.h). `make clean` when switching: the objects don't track it.
BUS ?= systemd
ifeq ($(BUS),basu)
CFLAGS += -DCTUI_WM_BASU $(shell pkg-config --cflags basu)
LDLIBS += $(shell pkg-config --libs basu)
else ifeq ($(BUS),systemd)
LDLIBS += -lsystemd
else
$(error BUS=$(BUS): systemd or basu)
endif

# Wayland protocol glue, generated: the clipboard's ext-data-control-v1,
# the outputs' xdg-output, idle's ext-idle-notify, and (not in
# wayland-protocols: vendored in protocols/) the wlroots window list's
# wlr-foreign-toplevel-management and idle's wlr-output-power-management;
# for the lock plugin, ext-session-lock, xdg-shell (its preview),
# fractional-scale and viewporter
WL_PROTOCOLS = $(shell pkg-config --variable=pkgdatadir wayland-protocols)
WL_XML = $(WL_PROTOCOLS)/staging/ext-data-control/ext-data-control-v1.xml \
	$(WL_PROTOCOLS)/unstable/xdg-output/xdg-output-unstable-v1.xml \
	$(WL_PROTOCOLS)/staging/ext-idle-notify/ext-idle-notify-v1.xml \
	protocols/wlr-foreign-toplevel-management-unstable-v1.xml \
	protocols/wlr-output-power-management-unstable-v1.xml
LOCK_XML = $(WL_PROTOCOLS)/staging/ext-session-lock/ext-session-lock-v1.xml \
	$(WL_PROTOCOLS)/stable/xdg-shell/xdg-shell.xml \
	$(WL_PROTOCOLS)/staging/fractional-scale/fractional-scale-v1.xml \
	$(WL_PROTOCOLS)/stable/viewporter/viewporter.xml
WL_NAMES = $(basename $(notdir $(WL_XML)))
LOCK_NAMES = $(basename $(notdir $(LOCK_XML)))
GEN_C = $(patsubst %,gen/%-protocol.c,$(WL_NAMES))
LOCK_GEN_C = $(patsubst %,gen/%-protocol.c,$(LOCK_NAMES))
GEN = $(patsubst %,gen/%-client-protocol.h,$(WL_NAMES) $(LOCK_NAMES)) \
	$(GEN_C) $(LOCK_GEN_C)
vpath %.xml $(dir $(WL_XML) $(LOCK_XML))

gen/%-client-protocol.h: %.xml
	@mkdir -p gen
	wayland-scanner client-header $< $@

gen/%-protocol.c: %.xml
	@mkdir -p gen
	wayland-scanner private-code $< $@

CTUI_SRC = $(wildcard $(CTUI_DIR)/src/*.c $(CTUI_DIR)/src/core/*.c $(CTUI_DIR)/src/widgets/*.c)
CTUI_HDR = $(wildcard $(CTUI_DIR)/src/*.h $(CTUI_DIR)/src/core/*.h $(CTUI_DIR)/src/widgets/*.h)
WM_SRC = $(wildcard src/*.c src/widgets/*.c) $(GEN_C)
WM_HDR = $(wildcard src/*.h src/widgets/*.h)

.DEFAULT_GOAL := all
all: ctui-wm plugins/lock.so plugins/viz.so

ctui-wm: $(CTUI_SRC) $(CTUI_HDR) $(WM_SRC) $(WM_HDR) $(GEN)
	$(CC) $(CFLAGS) -o ctui-wm $(CTUI_SRC) $(WM_SRC) $(LDLIBS)

# plugins/NAME/*.c -> plugins/NAME.so; plugin.c holds its vtable.
# -Bsymbolic: its calls to its own functions stay its own, whatever the
# binary exports
LOCK_SRC = $(wildcard plugins/lock/*.c)
LOCK_HDR = $(wildcard plugins/lock/*.h)

plugins/lock.so: $(LOCK_SRC) $(LOCK_HDR) $(WM_HDR) $(CTUI_HDR) $(GEN)
	$(CC) $(CFLAGS) $(LOCK_CFLAGS) -fPIC -shared -Wl,-Bsymbolic -o $@ $(LOCK_SRC) \
		$(LOCK_GEN_C) $(LOCK_LIBS) -lwayland-client

VIZ_SRC = $(wildcard plugins/viz/*.c)
VIZ_HDR = $(wildcard plugins/viz/*.h)

plugins/viz.so: $(VIZ_SRC) $(VIZ_HDR) $(UDSP_SRC) $(UDSP_HDR) $(WM_HDR) $(CTUI_HDR)
	$(CC) $(CFLAGS) $(VIZ_CFLAGS) -fPIC -shared -Wl,-Bsymbolic -o $@ $(VIZ_SRC) \
		$(UDSP_SRC) $(VIZ_LIBS) -lm

# tests/*.c against every source but main.c and the plugins' vtables (the
# plugins' code linked in directly), with ctui's test driver
TEST_SRC = $(wildcard tests/*.c)
TEST_BIN = $(patsubst tests/%.c,test-%,$(TEST_SRC))
LIB_SRC = $(filter-out src/main.c,$(WM_SRC)) \
	$(filter-out plugins/lock/plugin.c,$(LOCK_SRC)) $(LOCK_GEN_C) \
	$(filter-out plugins/viz/plugin.c,$(VIZ_SRC)) $(UDSP_SRC)

test-%: $(CTUI_SRC) $(CTUI_HDR) $(WM_SRC) $(WM_HDR) $(LOCK_SRC) $(LOCK_HDR) \
		$(VIZ_SRC) $(VIZ_HDR) $(UDSP_SRC) $(UDSP_HDR) $(GEN) tests/%.c
	$(CC) $(CFLAGS) $(LOCK_CFLAGS) $(VIZ_CFLAGS) -I$(CTUI_DIR)/tools -o $@ \
		$(CTUI_SRC) $(LIB_SRC) tests/$*.c $(LDLIBS) $(LOCK_LIBS) $(VIZ_LIBS)

# the loader and the zones against the real plugins
test-plugin_test test-zone_test: plugins/lock.so plugins/viz.so

test: $(TEST_BIN)
	@for t in $(TEST_BIN); do echo "-- $$t --"; ./$$t || exit 1; done

clean:
	rm -f ctui-wm plugins/*.so $(TEST_BIN)
	rm -rf gen

.PHONY: all clean test

PREFIX ?= $(HOME)/.local
UNIT_DIR ?= $(HOME)/.config/systemd/user
DOC_DIR = $(PREFIX)/share/doc/ctui-wm

# the binary and its plugins, the unit, the session switch, the wlroots session starter
# (ctui-wm-start + its target), the manual (`ctui-wm docs`) and
# its launcher entry. The config isn't touched (docs/getting-started.md).
install: ctui-wm plugins/lock.so plugins/viz.so
	install -Dm755 ctui-wm $(PREFIX)/bin/ctui-wm
	install -Dm755 plugins/lock.so $(PREFIX)/lib/ctui-wm/lock.so
	install -Dm755 plugins/viz.so $(PREFIX)/lib/ctui-wm/viz.so
	install -Dm755 contrib/ctui-wm-session $(PREFIX)/bin/ctui-wm-session
	install -Dm755 contrib/ctui-wm-start $(PREFIX)/bin/ctui-wm-start
	install -Dm644 contrib/ctui-wm.service $(UNIT_DIR)/ctui-wm.service
	install -Dm644 contrib/ctui-wm-session.target \
		$(UNIT_DIR)/ctui-wm-session.target
	install -Dm644 contrib/ctui-wm-docs.desktop \
		$(PREFIX)/share/applications/ctui-wm-docs.desktop
	rm -rf $(DOC_DIR)
	install -Dm644 -t $(DOC_DIR) docs/*.md config.example.json

.PHONY: install

# the lock screen's PAM service (contrib/pam.d/ctui-wm-lock): needs root,
# `sudo make install-pam`. Without it `ctui-wm lock` refuses to lock.
PAM_DIR ?= /etc/pam.d
install-pam:
	install -Dm644 contrib/pam.d/ctui-wm-lock $(DESTDIR)$(PAM_DIR)/ctui-wm-lock

.PHONY: install-pam

# a wl-copy/wl-paste stand-in for testing the clipboard (tools/wlclip_tool.c)
tools/wlclip_tool: tools/wlclip_tool.c $(GEN)
	$(CC) $(CFLAGS) -o $@ $< gen/ext-data-control-v1-protocol.c -lwayland-client
