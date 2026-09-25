CC = cc
# ctui is a git submodule (changes go to ctui's own repo first, see CLAUDE.md)
CTUI_DIR = ctui
ifeq ($(wildcard $(CTUI_DIR)/src/ctui.h),)
$(error $(CTUI_DIR)/ is empty: run `git submodule update --init`)
endif
# freetype/fontconfig/xkbcommon: the lock screen draws its own text and
# reads its own keys (raster.c, lock.c); PAM checks its password
# (lockauth.c)
LOCK_PKGS = freetype2 fontconfig xkbcommon
CFLAGS = -Wall -Wextra -std=c11 -I$(CTUI_DIR)/src -Isrc -Igen -g \
	$(shell pkg-config --cflags $(LOCK_PKGS))
LDLIBS = -lm -lwayland-client -lpam $(shell pkg-config --libs $(LOCK_PKGS))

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
# the outputs' xdg-output, idle's ext-idle-notify, the lock screen's
# ext-session-lock, xdg-shell (its preview), fractional-scale and
# viewporter, and (not in
# wayland-protocols: vendored in protocols/) the wlroots window list's
# wlr-foreign-toplevel-management and idle's wlr-output-power-management
WL_PROTOCOLS = $(shell pkg-config --variable=pkgdatadir wayland-protocols)
WL_XML = $(WL_PROTOCOLS)/staging/ext-data-control/ext-data-control-v1.xml \
	$(WL_PROTOCOLS)/unstable/xdg-output/xdg-output-unstable-v1.xml \
	$(WL_PROTOCOLS)/staging/ext-idle-notify/ext-idle-notify-v1.xml \
	$(WL_PROTOCOLS)/staging/ext-session-lock/ext-session-lock-v1.xml \
	$(WL_PROTOCOLS)/stable/xdg-shell/xdg-shell.xml \
	$(WL_PROTOCOLS)/staging/fractional-scale/fractional-scale-v1.xml \
	$(WL_PROTOCOLS)/stable/viewporter/viewporter.xml \
	protocols/wlr-foreign-toplevel-management-unstable-v1.xml \
	protocols/wlr-output-power-management-unstable-v1.xml
WL_NAMES = $(basename $(notdir $(WL_XML)))
GEN_C = $(patsubst %,gen/%-protocol.c,$(WL_NAMES))
GEN = $(patsubst %,gen/%-client-protocol.h,$(WL_NAMES)) $(GEN_C)
vpath %.xml $(dir $(WL_XML))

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

.DEFAULT_GOAL := ctui-wm

ctui-wm: $(CTUI_SRC) $(CTUI_HDR) $(WM_SRC) $(WM_HDR) $(GEN)
	$(CC) $(CFLAGS) -o ctui-wm $(CTUI_SRC) $(WM_SRC) $(LDLIBS)

# tests/*.c against every source but main.c, with ctui's test driver
TEST_SRC = $(wildcard tests/*.c)
TEST_BIN = $(patsubst tests/%.c,test-%,$(TEST_SRC))
LIB_SRC = $(filter-out src/main.c,$(WM_SRC))

test-%: $(CTUI_SRC) $(CTUI_HDR) $(WM_SRC) $(WM_HDR) $(GEN) tests/%.c
	$(CC) $(CFLAGS) -I$(CTUI_DIR)/tools -o $@ $(CTUI_SRC) $(LIB_SRC) tests/$*.c $(LDLIBS)

test: $(TEST_BIN)
	@for t in $(TEST_BIN); do echo "-- $$t --"; ./$$t || exit 1; done

clean:
	rm -f ctui-wm $(TEST_BIN)
	rm -rf gen

.PHONY: clean test

PREFIX ?= $(HOME)/.local
UNIT_DIR ?= $(HOME)/.config/systemd/user
DOC_DIR = $(PREFIX)/share/doc/ctui-wm

# the binary, the unit, the session switch, the wlroots session starter
# (ctui-wm-start + its target), the manual (`ctui-wm docs`) and
# its launcher entry. The config isn't touched (docs/getting-started.md).
install: ctui-wm
	install -Dm755 ctui-wm $(PREFIX)/bin/ctui-wm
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
