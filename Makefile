CC = cc
# ctui is a git submodule (changes go to ctui's own repo first, see CLAUDE.md)
CTUI_DIR = ctui
ifeq ($(wildcard $(CTUI_DIR)/src/ctui.h),)
$(error $(CTUI_DIR)/ is empty: run `git submodule update --init`)
endif
CFLAGS = -Wall -Wextra -std=c11 -I$(CTUI_DIR)/src -Isrc -Igen -g
LDLIBS = -lm -lsystemd -lwayland-client

# Wayland protocol glue (the clipboard's ext-data-control-v1), generated
WL_PROTOCOLS = $(shell pkg-config --variable=pkgdatadir wayland-protocols)
WL_XML = $(WL_PROTOCOLS)/staging/ext-data-control/ext-data-control-v1.xml
GEN = gen/ext-data-control-v1-client-protocol.h gen/ext-data-control-v1-protocol.c

gen/ext-data-control-v1-client-protocol.h: $(WL_XML)
	@mkdir -p gen
	wayland-scanner client-header $< $@

gen/ext-data-control-v1-protocol.c: $(WL_XML)
	@mkdir -p gen
	wayland-scanner private-code $< $@

CTUI_SRC = $(wildcard $(CTUI_DIR)/src/*.c $(CTUI_DIR)/src/core/*.c $(CTUI_DIR)/src/widgets/*.c)
CTUI_HDR = $(wildcard $(CTUI_DIR)/src/*.h $(CTUI_DIR)/src/core/*.h $(CTUI_DIR)/src/widgets/*.h)
WM_SRC = $(wildcard src/*.c src/widgets/*.c) gen/ext-data-control-v1-protocol.c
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

# the binary, the unit, the session switch, the manual (`ctui-wm docs`) and
# its launcher entry. The config isn't touched (docs/getting-started.md).
install: ctui-wm
	install -Dm755 ctui-wm $(PREFIX)/bin/ctui-wm
	install -Dm755 contrib/ctui-wm-session $(PREFIX)/bin/ctui-wm-session
	install -Dm644 contrib/ctui-wm.service $(UNIT_DIR)/ctui-wm.service
	install -Dm644 contrib/ctui-wm-docs.desktop \
		$(PREFIX)/share/applications/ctui-wm-docs.desktop
	rm -rf $(DOC_DIR)
	install -Dm644 -t $(DOC_DIR) docs/*.md config.example.json

.PHONY: install

# a wl-copy/wl-paste stand-in for testing the clipboard (tools/wlclip_tool.c)
tools/wlclip_tool: tools/wlclip_tool.c $(GEN)
	$(CC) $(CFLAGS) -o $@ $< gen/ext-data-control-v1-protocol.c -lwayland-client
