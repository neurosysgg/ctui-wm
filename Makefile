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

# the river plugin (plugins/river/): ctui-wm as river 0.4's window manager
# (`ctui-wm wm`); xkbcommon names its keys, and its window frames are
# drawn with the lock plugin's raster.c (freetype/fontconfig: in the WM
# process only). river's protocols come with river (river-protocols.pc),
# vendored in protocols/ for building without it.
RIVER_PKGS = freetype2 fontconfig xkbcommon
RIVER_CFLAGS = -Iplugins/river -Iplugins/lock $(shell pkg-config --cflags $(RIVER_PKGS))
RIVER_LIBS = $(shell pkg-config --libs $(RIVER_PKGS))
UDSP_HDR = $(wildcard $(UDSP_DIR)/src/*.h)

# ctui-vms (apps/vms/): libvirt's client, and libxml2 for a domain's XML
# (libvirt loads it anyway). Without them it's left out, its test too.
VMS_PKGS = libvirt libxml-2.0
HAVE_VMS := $(shell pkg-config --exists $(VMS_PKGS) && echo 1)
ifeq ($(HAVE_VMS),1)
VMS_CFLAGS = $(shell pkg-config --cflags $(VMS_PKGS))
VMS_LIBS = $(shell pkg-config --libs $(VMS_PKGS))
else
NO_APPS = vms
endif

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
# wlr-foreign-toplevel-management, idle's wlr-output-power-management and
# the monitors' wlr-output-management;
# for the lock plugin, ext-session-lock, xdg-shell (its preview),
# fractional-scale and viewporter
WL_PROTOCOLS = $(shell pkg-config --variable=pkgdatadir wayland-protocols)
WL_XML = $(WL_PROTOCOLS)/staging/ext-data-control/ext-data-control-v1.xml \
	$(WL_PROTOCOLS)/unstable/xdg-output/xdg-output-unstable-v1.xml \
	$(WL_PROTOCOLS)/staging/ext-idle-notify/ext-idle-notify-v1.xml \
	protocols/wlr-foreign-toplevel-management-unstable-v1.xml \
	protocols/wlr-output-power-management-unstable-v1.xml \
	protocols/wlr-output-management-unstable-v1.xml
LOCK_XML = $(WL_PROTOCOLS)/staging/ext-session-lock/ext-session-lock-v1.xml \
	$(WL_PROTOCOLS)/stable/xdg-shell/xdg-shell.xml \
	$(WL_PROTOCOLS)/staging/fractional-scale/fractional-scale-v1.xml \
	$(WL_PROTOCOLS)/stable/viewporter/viewporter.xml
RIVER_XML = protocols/river-window-management-v1.xml \
	protocols/river-xkb-bindings-v1.xml protocols/river-layer-shell-v1.xml \
	protocols/river-input-management-v1.xml protocols/river-xkb-config-v1.xml \
	protocols/river-libinput-config-v1.xml \
	$(WL_PROTOCOLS)/staging/single-pixel-buffer/single-pixel-buffer-v1.xml \
	$(WL_PROTOCOLS)/staging/cursor-shape/cursor-shape-v1.xml \
	$(WL_PROTOCOLS)/stable/tablet/tablet-v2.xml
WL_NAMES = $(basename $(notdir $(WL_XML)))
LOCK_NAMES = $(basename $(notdir $(LOCK_XML)))
RIVER_NAMES = $(basename $(notdir $(RIVER_XML)))
GEN_C = $(patsubst %,gen/%-protocol.c,$(WL_NAMES))
LOCK_GEN_C = $(patsubst %,gen/%-protocol.c,$(LOCK_NAMES))
RIVER_GEN_C = $(patsubst %,gen/%-protocol.c,$(RIVER_NAMES))
GEN = $(patsubst %,gen/%-client-protocol.h,$(WL_NAMES) $(LOCK_NAMES) \
	$(RIVER_NAMES)) $(GEN_C) $(LOCK_GEN_C) $(RIVER_GEN_C)
vpath %.xml $(dir $(WL_XML) $(LOCK_XML) $(RIVER_XML))

gen/%-client-protocol.h: %.xml
	@mkdir -p gen
	wayland-scanner client-header $< $@

gen/%-protocol.c: %.xml
	@mkdir -p gen
	wayland-scanner private-code $< $@

CTUI_SRC = $(wildcard $(CTUI_DIR)/src/*.c $(CTUI_DIR)/src/core/*.c $(CTUI_DIR)/src/widgets/*.c)
CTUI_HDR = $(wildcard $(CTUI_DIR)/src/*.h $(CTUI_DIR)/src/core/*.h $(CTUI_DIR)/src/widgets/*.h)
# src/app/ is the built-in apps' shell (app/appshell.h): theirs, not ctui-wm's
WM_SRC = $(filter-out src/app/%,$(wildcard src/*.c src/*/*.c)) $(GEN_C)
WM_HDR = $(wildcard src/*.h src/*/*.h)

# the built-in apps: apps/NAME/*.c -> ctui-NAME, on ctui, the shell and
# the few ctui-wm pieces it needs (config, JSON, the hub); nothing else of
# ctui-wm's, so an app's binary stays small. An app naming more adds them
# in APP_EXTRA_NAME.
APPS = $(filter-out $(NO_APPS),$(notdir $(wildcard apps/*)))
APP_BINS = $(patsubst %,ctui-%,$(APPS))
APP_LIB = $(wildcard src/app/*.c) src/json.c src/jsonedit.c src/config.c src/hub.c \
	src/hubconn.c src/xdg/mime.c src/xdg/apps.c src/kittyctl.c
# ctui-files: the clipboard (copying and pasting files), the plugin loader
# (archives: plugins/archive.so), zsh's completion for "Go to" (the
# launcher's)
APP_EXTRA_files = src/compositor/wlsel.c gen/ext-data-control-v1-protocol.c \
	src/plugin.c src/launcher/launcher.c src/launcher/zcomp.c
APP_LIBS_files = -lwayland-client
# ctui-settings: the window manager's own check of "wm" before a save, the
# monitors (wlr-output-management)
APP_EXTRA_settings = plugins/river/rules.c plugins/river/inputconf.c \
	src/compositor/outman.c gen/wlr-output-management-unstable-v1-protocol.c \
	src/xdg/ini.c
APP_CFLAGS_settings = -Iplugins/river $(shell pkg-config --cflags xkbcommon)
APP_LIBS_settings = $(shell pkg-config --libs xkbcommon) -lwayland-client
APP_CFLAGS_vms = $(VMS_CFLAGS)
APP_LIBS_vms = $(VMS_LIBS)

.DEFAULT_GOAL := all
all: ctui-wm plugins/lock.so plugins/viz.so plugins/river.so plugins/wiz.so plugins/hidpp.so \
	plugins/shot.so plugins/archive.so plugins/vms.so $(APP_BINS)

ctui-wm: $(CTUI_SRC) $(CTUI_HDR) $(WM_SRC) $(WM_HDR) $(GEN)
	$(CC) $(CFLAGS) -o ctui-wm $(CTUI_SRC) $(WM_SRC) $(LDLIBS)

.SECONDEXPANSION:
$(APP_BINS): ctui-%: $$(wildcard apps/%/*.c apps/%/*.h) $(APP_LIB) $(CTUI_SRC) \
		$(CTUI_HDR) $(WM_HDR) $(GEN) $$(APP_EXTRA_$$*)
	$(CC) $(CFLAGS) $(APP_CFLAGS_$*) -Iapps/$* -o $@ $(CTUI_SRC) $(APP_LIB) \
		$(wildcard apps/$*/*.c) $(APP_EXTRA_$*) -lm $(APP_LIBS_$*)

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

# the WiZ lights plugin: plain UDP, nothing to link but libm
WIZ_SRC = $(wildcard plugins/wiz/*.c)
WIZ_HDR = $(wildcard plugins/wiz/*.h)

plugins/wiz.so: $(WIZ_SRC) $(WIZ_HDR) $(WM_HDR) $(CTUI_HDR)
	$(CC) $(CFLAGS) -Iplugins/wiz -fPIC -shared -Wl,-Bsymbolic -o $@ \
		$(WIZ_SRC) -lm

# Logitech mice over HID++ (hidraw): nothing to link
HIDPP_SRC = $(wildcard plugins/hidpp/*.c)
HIDPP_HDR = $(wildcard plugins/hidpp/*.h)

plugins/hidpp.so: $(HIDPP_SRC) $(HIDPP_HDR) $(WM_HDR) $(CTUI_HDR)
	$(CC) $(CFLAGS) -Iplugins/hidpp -fPIC -shared -Wl,-Bsymbolic -o $@ \
		$(HIDPP_SRC)

# the screenshot popup: nothing to link (grim and slurp do the capture)
SHOT_SRC = $(wildcard plugins/shot/*.c)
SHOT_HDR = $(wildcard plugins/shot/*.h)

plugins/shot.so: $(SHOT_SRC) $(SHOT_HDR) $(WM_HDR) $(CTUI_HDR)
	$(CC) $(CFLAGS) -Iplugins/shot -fPIC -shared -Wl,-Bsymbolic -o $@ \
		$(SHOT_SRC)

# archives for ctui-files: libarchive, and what it pulls in (libcrypto,
# libxml2, ICU), only once an archive is opened
ARCH_SRC = $(wildcard plugins/archive/*.c)
ARCH_HDR = $(wildcard plugins/archive/*.h)

plugins/archive.so: $(ARCH_SRC) $(ARCH_HDR) $(WM_HDR) $(CTUI_HDR)
	$(CC) $(CFLAGS) -Iplugins/archive -fPIC -shared -Wl,-Bsymbolic -o $@ \
		$(ARCH_SRC) -larchive

# the vms bar widget: libvirt, only in a zone that shows it
VMSW_SRC = $(wildcard plugins/vms/*.c)
VMSW_HDR = $(wildcard plugins/vms/*.h)

plugins/vms.so: $(VMSW_SRC) $(VMSW_HDR) $(WM_HDR) $(CTUI_HDR)
	$(CC) $(CFLAGS) $(VMS_CFLAGS) -Iplugins/vms -fPIC -shared -Wl,-Bsymbolic \
		-o $@ $(VMSW_SRC) $(VMS_LIBS)

RIVER_SRC = $(wildcard plugins/river/*.c)
RIVER_HDR = $(wildcard plugins/river/*.h)

# the frames' fractional scale + viewporter glue comes from the lock's
RIVER_SHARED = plugins/lock/raster.c gen/fractional-scale-v1-protocol.c \
	gen/viewporter-protocol.c

plugins/river.so: $(RIVER_SRC) $(RIVER_HDR) $(WM_HDR) $(CTUI_HDR) $(GEN) \
		plugins/lock/raster.h $(RIVER_SHARED)
	$(CC) $(CFLAGS) $(RIVER_CFLAGS) -fPIC -shared -Wl,-Bsymbolic -o $@ \
		$(RIVER_SRC) $(RIVER_SHARED) $(RIVER_GEN_C) $(RIVER_LIBS) -lwayland-client -lm

# tests/*.c against every source but main.c and the plugins' vtables (the
# plugins' code linked in directly), with ctui's test driver
TEST_SRC = $(filter-out $(patsubst %,tests/%_test.c,$(NO_APPS)),$(wildcard tests/*.c))
TEST_BIN = $(patsubst tests/%.c,test-%,$(TEST_SRC))
LIB_SRC = $(filter-out src/main.c,$(WM_SRC)) $(wildcard src/app/*.c) \
	$(filter-out apps/%/main.c $(patsubst %,apps/%/%,$(NO_APPS)),$(wildcard apps/*/*.c)) \
	$(filter-out plugins/lock/plugin.c,$(LOCK_SRC)) $(LOCK_GEN_C) \
	$(filter-out plugins/viz/plugin.c,$(VIZ_SRC)) $(UDSP_SRC) \
	$(filter-out plugins/river/plugin.c,$(RIVER_SRC)) $(RIVER_GEN_C) \
	$(filter-out plugins/wiz/plugin.c,$(WIZ_SRC)) \
	$(filter-out plugins/hidpp/plugin.c,$(HIDPP_SRC)) \
	$(filter-out plugins/shot/plugin.c,$(SHOT_SRC)) \
	$(filter-out plugins/archive/plugin.c,$(ARCH_SRC)) \
	$(filter-out plugins/vms/plugin.c,$(VMSW_SRC))

test-%: $(CTUI_SRC) $(CTUI_HDR) $(WM_SRC) $(WM_HDR) $(LOCK_SRC) $(LOCK_HDR) \
		$(VIZ_SRC) $(VIZ_HDR) $(UDSP_SRC) $(UDSP_HDR) $(RIVER_SRC) $(RIVER_HDR) \
		$(WIZ_SRC) $(WIZ_HDR) $(HIDPP_SRC) $(HIDPP_HDR) $(SHOT_SRC) $(SHOT_HDR) $(ARCH_SRC) $(ARCH_HDR) \
		$(VMSW_SRC) $(VMSW_HDR) \
		$(GEN) tests/%.c $(wildcard apps/*/*.c apps/*/*.h)
	$(CC) $(CFLAGS) $(LOCK_CFLAGS) $(VIZ_CFLAGS) $(RIVER_CFLAGS) -Iplugins/wiz -Iplugins/hidpp -Iplugins/shot \
		-Iplugins/archive -Iplugins/vms -Iapps \
		$(VMS_CFLAGS) -I$(CTUI_DIR)/tools -o $@ $(CTUI_SRC) $(LIB_SRC) tests/$*.c \
		$(LDLIBS) $(LOCK_LIBS) $(VIZ_LIBS) $(RIVER_LIBS) $(VMS_LIBS) -larchive

# the loader and the zones against the real plugins
test-plugin_test test-zone_test: plugins/lock.so plugins/viz.so plugins/river.so \
		plugins/wiz.so

test: $(TEST_BIN)
	@for t in $(TEST_BIN); do echo "-- $$t --"; ./$$t || exit 1; done

clean:
	rm -f ctui-wm plugins/*.so $(TEST_BIN) $(APP_BINS)
	rm -rf gen

.PHONY: all clean test

PREFIX ?= $(HOME)/.local
UNIT_DIR ?= $(HOME)/.config/systemd/user
DOC_DIR = $(PREFIX)/share/doc/ctui-wm

# the binary and its plugins, the unit, the session switch, the wlroots session starter
# (ctui-wm-start + its target), the manual (`ctui-wm docs`) and
# its launcher entry, the built-in apps (ctui-NAME, contrib/ctui-NAME.desktop),
# the file chooser portal's backend file (inert until portals.conf picks it).
# The config isn't touched (docs/getting-started.md).
install: ctui-wm plugins/lock.so plugins/viz.so plugins/river.so plugins/wiz.so plugins/hidpp.so \
	plugins/shot.so plugins/archive.so plugins/vms.so $(APP_BINS)
	install -Dm755 ctui-wm $(PREFIX)/bin/ctui-wm
	install -Dm755 plugins/lock.so $(PREFIX)/lib/ctui-wm/lock.so
	install -Dm755 plugins/viz.so $(PREFIX)/lib/ctui-wm/viz.so
	install -Dm755 plugins/river.so $(PREFIX)/lib/ctui-wm/river.so
	install -Dm755 plugins/wiz.so $(PREFIX)/lib/ctui-wm/wiz.so
	install -Dm755 plugins/hidpp.so $(PREFIX)/lib/ctui-wm/hidpp.so
	install -Dm755 plugins/shot.so $(PREFIX)/lib/ctui-wm/shot.so
	install -Dm755 plugins/archive.so $(PREFIX)/lib/ctui-wm/archive.so
	install -Dm755 plugins/vms.so $(PREFIX)/lib/ctui-wm/vms.so
	install -Dm755 contrib/ctui-wm-session $(PREFIX)/bin/ctui-wm-session
	install -Dm755 contrib/ctui-wm-start $(PREFIX)/bin/ctui-wm-start
	install -Dm644 contrib/ctui-wm.service $(UNIT_DIR)/ctui-wm.service
	install -Dm644 contrib/ctui-wm-session.target \
		$(UNIT_DIR)/ctui-wm-session.target
	install -Dm644 contrib/ctui-wm-docs.desktop \
		$(PREFIX)/share/applications/ctui-wm-docs.desktop
	install -Dm644 contrib/ctui-wm.portal \
		$(PREFIX)/share/xdg-desktop-portal/portals/ctui-wm.portal
	for a in $(APP_BINS); do \
		install -Dm755 $$a $(PREFIX)/bin/$$a && \
		install -Dm644 contrib/$$a.desktop \
			$(PREFIX)/share/applications/$$a.desktop || exit 1; \
	done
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

# a pointer drag (or click) in a headless/nested compositor (tools/vptr.c)
tools/vptr: tools/vptr.c gen/wlr-virtual-pointer-unstable-v1-client-protocol.h \
		gen/wlr-virtual-pointer-unstable-v1-protocol.c
	$(CC) $(CFLAGS) -o $@ $< gen/wlr-virtual-pointer-unstable-v1-protocol.c \
		-lwayland-client

# a screenshot of a headless/nested compositor (tools/wlshot.c;
# ext-foreign-toplevel-list only for the capture source's types)
SHOT_XML = $(WL_PROTOCOLS)/staging/ext-image-capture-source/ext-image-capture-source-v1.xml \
	$(WL_PROTOCOLS)/staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml \
	$(WL_PROTOCOLS)/staging/ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml
SHOT_NAMES = $(basename $(notdir $(SHOT_XML)))
vpath %.xml $(dir $(SHOT_XML))

tools/wlshot: tools/wlshot.c $(patsubst %,gen/%-client-protocol.h,$(SHOT_NAMES)) \
		$(patsubst %,gen/%-protocol.c,$(SHOT_NAMES))
	$(CC) $(CFLAGS) -o $@ $< $(patsubst %,gen/%-protocol.c,$(SHOT_NAMES)) \
		-lwayland-client
