CC = cc
# ctui is a git submodule (changes go to ctui's own repo first, see CLAUDE.md)
CTUI_DIR = ctui
ifeq ($(wildcard $(CTUI_DIR)/src/ctui.h),)
$(error $(CTUI_DIR)/ is empty: run `git submodule update --init`)
endif
# -O2 by default, debug info kept (gdb, heaptrack); `make OPT=-O0` for an
# unoptimized build, in objects of its own (build/BUS-OPT/, below).
# -Wno-format-truncation: snprintf's cut is the intended bound here (labels,
# status lines, path joins), and -O2's value ranges flag every one of them
OPT ?= -O2
# `make ARCH=native` (or x86-64-v3, ...): code for this CPU family only
# (AVX2 on the user's Ryzen), in objects of its own; the default runs on
# any x86-64. What it buys: c-udsp/bench/README.md, HISTORY.md session 79
ARCH ?=
# -ffunction-sections -fdata-sections: a section per function and object,
# so the apps' link (--gc-sections, below) drops what they never call
CFLAGS = -Wall -Wextra -Wno-format-truncation $(WARN) -std=c11 -I$(CTUI_DIR)/src -Isrc \
	-Igen -I$(SERVE_DIR)/src -I$(MARKUP_DIR) -g $(OPT) $(if $(ARCH),-march=$(ARCH)) -ffunction-sections -fdata-sections
# -rdynamic: plugins (src/base/plugin.h) use ctui and ctui-wm from the binary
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
ifeq ($(wildcard $(UDSP_DIR)/src/base/fft.h),)
$(error $(UDSP_DIR)/ is empty: run `git submodule update --init`)
endif
VIZ_PKGS = libpipewire-0.3
VIZ_CFLAGS = -Iplugins/viz -I$(UDSP_DIR)/src $(shell pkg-config --cflags $(VIZ_PKGS))
VIZ_LIBS = $(shell pkg-config --libs $(VIZ_PKGS))
UDSP_SRC = $(wildcard $(UDSP_DIR)/src/*/*.c)

# c-serve, the HTTP/TLS stack under the net plugin (a submodule like
# c-µdsp; changes go to ../c-serve first). Its request and reply types
# are plugin.h's, so its headers are on everyone's path
SERVE_DIR = c-serve
ifeq ($(wildcard $(SERVE_DIR)/src/http_types.h),)
$(error $(SERVE_DIR)/ is empty: run `git submodule update --init`)
endif
# named, not a wildcard: c-serve's own host (the loop, its pool, ACME,
# the tarpit) is cserve's alone and wants its kit/ on the path
SERVE_SRC = $(addprefix $(SERVE_DIR)/src/,http.c httpd.c conn.c tls.c net.c \
	coding.c listen.c static.c cgi.c process.c route.c log.c)

# c-markup, HTML / CSS / markdown into lines (a submodule like c-serve;
# changes go to ../c-markup first): what ctui-web, feeds, files and mail
# lay out, drawn by src/markup/view.c. Its headers are "markup/X.h" from
# its root, after src/ (whose markup/ holds only the view)
MARKUP_DIR = c-markup
ifeq ($(wildcard $(MARKUP_DIR)/markup/markup.h),)
$(error $(MARKUP_DIR)/ is empty: run `git submodule update --init`)
endif
MARKUP_SRC = $(wildcard $(MARKUP_DIR)/markup/*.c)

# the river plugin (plugins/river/): ctui-wm as river 0.4's window manager
# (`ctui-wm wm`); xkbcommon names its keys, and its window frames are
# drawn with the lock plugin's raster.c (freetype/fontconfig: in the WM
# process only). river's protocols come with river (river-protocols.pc),
# vendored in protocols/ for building without it.
RIVER_PKGS = freetype2 fontconfig xkbcommon
RIVER_CFLAGS = -Iplugins/river -Iplugins/lock $(shell pkg-config --cflags $(RIVER_PKGS))
RIVER_LIBS = $(shell pkg-config --libs $(RIVER_PKGS))
UDSP_HDR = $(wildcard $(UDSP_DIR)/src/*/*.h)

# ctui-vms (apps/vms/): libvirt's client, and libxml2 for a domain's XML
# (libvirt loads it anyway). Without them it's left out, its test too.
VMS_PKGS = libvirt libxml-2.0
HAVE_VMS := $(shell pkg-config --exists $(VMS_PKGS) && echo 1)
ifeq ($(HAVE_VMS),1)
VMS_CFLAGS = $(shell pkg-config --cflags $(VMS_PKGS))
VMS_LIBS = $(shell pkg-config --libs $(VMS_PKGS))
else
NO_APPS += vms
endif

# ctui-host (apps/host/): the panel host (notes/kittyless.md z5) -- the
# zones of "renderer": "ctui" as layer surfaces painted by ctui's src/vk/
# on one device, linked to the zones by ctui's src/link/; what the font
# lacks from fontconfig + freetype (the lock's raster.c), colour emoji and
# their sequences through HarfBuzz (the lock's emoji.c). Vulkan, glslc,
# xxd, xkbcommon, fontconfig, freetype and harfbuzz for it alone; without
# them it's left out (its tests don't need them: hostctl.c is plain C)
HOST_PKGS = vulkan xkbcommon fontconfig freetype2 harfbuzz
HB_CFLAGS = $(shell pkg-config --cflags harfbuzz 2>/dev/null)
HB_LIBS = $(shell pkg-config --libs harfbuzz 2>/dev/null)
ifneq ($(shell pkg-config --exists harfbuzz && echo 1),1)
NO_TESTS += emoji
endif
HAVE_HOST := $(shell command -v glslc >/dev/null && command -v xxd >/dev/null && \
	pkg-config --exists $(HOST_PKGS) && echo 1)
ifneq ($(HAVE_HOST),1)
NO_APPS += host
endif

# ctui-nodefs (apps/nodefs/): the control nodes' files over FUSE
# (notes/nodes.md); libfuse3 only for this binary. Without it it's left
# out, its tests too.
HAVE_FUSE := $(shell pkg-config --exists fuse3 && echo 1)
ifeq ($(HAVE_FUSE),1)
APP_CFLAGS_nodefs = $(shell pkg-config --cflags fuse3)
APP_LIBS_nodefs = $(shell pkg-config --libs fuse3)
else
NO_APPS += nodefs
NO_TESTS += nodefs_mount
endif

# ctui-audio (apps/audio/): libsndfile reads and writes the files (its 8
# codec libraries come with it: only this binary links it), PipeWire plays,
# c-µdsp summarizes. Without them it's left out, its test too.
AUDIO_PKGS = sndfile libpipewire-0.3
HAVE_AUDIO := $(shell pkg-config --exists $(AUDIO_PKGS) && echo 1)
ifeq ($(HAVE_AUDIO),1)
AUDIO_CFLAGS = $(shell pkg-config --cflags $(AUDIO_PKGS))
AUDIO_LIBS = $(shell pkg-config --libs $(AUDIO_PKGS))
else
NO_APPS += audio
endif

# ctui-term (apps/term/): a terminal of our own (notes/terminal.md), the
# emulation libghostty-vt's -- built outside (Zig 0.17, its release
# tarball; the note's t0) into GHOSTTY_VT_DIR, linked statically into
# this binary and its test only. Without it both are left out.
GHOSTTY_VT_DIR ?= $(HOME)/.local/opt/libghostty-vt-1.0.0
GHOSTTY_VT_LIB = $(GHOSTTY_VT_DIR)/lib/libghostty-vt.a
HAVE_GHOSTTY_VT := $(shell [ -f $(GHOSTTY_VT_DIR)/include/ghostty/vt.h ] && \
	[ -f $(GHOSTTY_VT_LIB) ] && echo 1)
ifeq ($(HAVE_GHOSTTY_VT),1)
APP_CFLAGS_term = -I$(GHOSTTY_VT_DIR)/include
APP_LIBS_term = $(GHOSTTY_VT_LIB) -lwayland-client
# the look's palette (kitty's), the clipboard (ctui-files' wlsel), the
# multiplexer's planners (mux.c) and its strip's drawing (tabstrip.c)
APP_EXTRA_term = src/base/kittyconf.c src/compositor/wlsel.c \
	gen/ext-data-control-v1-protocol.c src/mux.c src/widgets/tabstrip.c \
	src/widgets/hover.c src/widgets/lookbits.c src/base/winsize.c \
	src/launcher/dirs.c
else
NO_APPS += term
endif

# `make SAN=1 test`: AddressSanitizer + UBSan (leaks, overflows,
# use-after-free, undefined behaviour at run time), objects of their own
# (build/BUS-OPT-san/) beside the plain ones
SAN ?=
ifneq ($(SAN),)
CFLAGS += -fsanitize=address,undefined,float-cast-overflow -fno-omit-frame-pointer
# any undefined behaviour fails the test; tools/lsan.supp: the leaks that
# are by design or libraries'
export UBSAN_OPTIONS = print_stacktrace=1:halt_on_error=1
export LSAN_OPTIONS = suppressions=$(CURDIR)/tools/lsan.supp:print_suppressions=0
endif

# `make TSAN=1 test`: ThreadSanitizer (data races, lock order between the
# threads: ctui-web's fetch workers, the services, ...), objects of their
# own (build/BUS-OPT-tsan/); can't be combined with SAN. tools/tsan.supp:
# the races that are libraries', each said why
TSAN ?=
ifneq ($(TSAN),)
ifneq ($(SAN),)
$(error SAN and TSAN can't be combined)
endif
CFLAGS += -fsanitize=thread -fno-omit-frame-pointer
export TSAN_OPTIONS = halt_on_error=1:second_deadlock_stack=1:suppressions=$(CURDIR)/tools/tsan.supp
# its _exit() flushes stdio: a suite's forked child would repeat the
# suite's buffered lines (tools/run_tests.sh)
export TEST_WRAP = stdbuf -oL
endif

# the tests' and fuzzers' binaries: out of the top level, beside the objects
BIN = build/bin

# `make FUZZ=1 build/bin/fuzz-NAME`: tools/fuzz/NAME.c as a libFuzzer binary (clang,
# with ASan+UBSan), objects of their own (build/BUS-OPT-fuzz/); run with
# tools/fuzz.py
FUZZ ?=
FUZZ_BIN = $(patsubst tools/fuzz/%.c,$(BIN)/fuzz-%,$(wildcard tools/fuzz/*.c))
ifneq ($(FUZZ),)
CC = clang
CFLAGS += -fsanitize=fuzzer-no-link,address,undefined -fno-omit-frame-pointer
endif

# sd-bus: libsystemd, or `make BUS=basu` for basu (sd-bus without systemd,
# src/base/bus.h). Each has its own objects (build/BUS-OPT/), so switching back
# and forth rebuilds only what changed since.
BUS ?= systemd
ifeq ($(BUS),basu)
CFLAGS += -DCTUI_WM_BASU $(shell pkg-config --cflags basu)
BUS_LIBS = $(shell pkg-config --libs basu)
else ifeq ($(BUS),systemd)
BUS_LIBS = -lsystemd
else
$(error BUS=$(BUS): systemd or basu)
endif
LDLIBS += $(BUS_LIBS)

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

CTUI_SRC = $(wildcard $(CTUI_DIR)/src/*.c $(CTUI_DIR)/src/core/*.c $(CTUI_DIR)/src/widgets/*.c \
	$(CTUI_DIR)/src/json/*.c $(CTUI_DIR)/src/look/*.c $(CTUI_DIR)/src/query/*.c \
	$(CTUI_DIR)/src/node/*.c $(CTUI_DIR)/src/link/*.c)
CTUI_HDR = $(wildcard $(CTUI_DIR)/src/*.h $(CTUI_DIR)/src/core/*.h $(CTUI_DIR)/src/widgets/*.h \
	$(CTUI_DIR)/src/json/*.h $(CTUI_DIR)/src/look/*.h $(CTUI_DIR)/src/query/*.h \
	$(CTUI_DIR)/src/node/*.h $(CTUI_DIR)/src/link/*.h)
# src/app/ is the built-in apps' shell (app/appshell.h), src/webview/ the page
# view the apps showing HTML draw through: theirs, not ctui-wm's;
# app/tray.c (sd-bus) only for the apps with a tray item (APP_EXTRA_*)
WM_SRC = $(filter-out src/app/% src/webview/% src/markup/% src/web/%,$(wildcard src/*.c src/*/*.c)) \
	$(GEN_C)
WM_HDR = $(wildcard src/*.h src/*/*.h)

# the built-in apps: apps/NAME/*.c (the logic, which the tests link too)
# and apps/NAME/ui/*.c (the screen: only the app links it) -> ctui-NAME,
# on ctui, the shell and the few ctui-wm pieces it needs (config, JSON,
# the hub, the look its controls are drawn in); nothing else of ctui-wm's,
# so an app's binary stays small. An app naming more adds them in
# APP_EXTRA_NAME.
APPS = $(filter-out $(NO_APPS),$(notdir $(wildcard apps/*)))
APP_BINS = $(patsubst %,ctui-%,$(APPS))
APP_LIB = $(filter-out src/app/tray.c,$(wildcard src/app/*.c)) $(wildcard src/webview/*.c src/markup/*.c src/web/*.c) $(MARKUP_SRC) src/base/jsonedit.c src/base/fileread.c src/base/md5.c src/base/sha2.c \
	src/base/charset.c src/base/plugin.c src/base/hostmsg.c \
	src/base/config.c src/base/hub.c src/base/hubconn.c src/base/kittyctl.c \
	src/base/spawn.c src/xdg/mime.c src/xdg/apps.c \
	src/widgets/lookicons.c \
	src/xdg/icons.c src/xdg/icontheme.c
# ctui-files: the clipboard (copying and pasting files), the plugin loader
# (archives: plugins/archive.so), zsh's completion for "Go to" (the
# launcher's, which needs its sites.h); threads for the index's folder
# checks
APP_EXTRA_files = src/compositor/wlsel.c gen/ext-data-control-v1-protocol.c \
	src/launcher/launcher.c src/launcher/zcomp.c src/launcher/dirs.c src/base/sites.c
APP_LIBS_files = -lwayland-client -lpthread
# ctui-dial (notes/dial.md): the launcher's brains (candidates, zsh's
# completion, the searches) and the recent directories
APP_EXTRA_dial = src/launcher/launcher.c src/launcher/zcomp.c \
	src/launcher/dirs.c src/base/sites.c
# ctui-settings: the window manager's own check of "wm" before a save, the
# monitors (wlr-output-management)
APP_EXTRA_settings = plugins/river/rules.c plugins/river/inputconf.c \
	src/compositor/outman.c gen/wlr-output-management-unstable-v1-protocol.c \
	src/xdg/ini.c
APP_CFLAGS_settings = -Iplugins/river $(shell pkg-config --cflags xkbcommon)
APP_LIBS_settings = $(shell pkg-config --libs xkbcommon) -lwayland-client
APP_CFLAGS_vms = $(VMS_CFLAGS)
APP_LIBS_vms = $(VMS_LIBS)
# ctui-audio: PipeWire's graph (the sources to record from) is viz's
APP_EXTRA_audio = plugins/viz/pwgraph.c
APP_CFLAGS_audio = -I$(UDSP_DIR)/src -Iplugins/viz $(AUDIO_CFLAGS)
APP_LIBS_audio = $(AUDIO_LIBS) -lpthread
APP_OBJ_audio = $(UDSP_OBJ)
# ctui-mail: finding Thunderbird's profile and reading its logins.json are
# plugins/moz's pure half
# (its key database is moz.so: NSS stays out); IMAP, SMTP and the OAuth2
# refresh over plugins/net's client, linked in (mbedtls: this binary's);
# `ctui-mail watch` is a tray item and sends notifications (sd-bus)
APP_EXTRA_mail = plugins/moz/profile.c plugins/moz/logins.c src/xdg/ini.c \
	src/base/bus.c src/app/tray.c src/widgets/editor.c \
	$(NET_CLIENT_SRC)
APP_CFLAGS_mail = -Iplugins/moz $(NET_CFLAGS)
APP_LIBS_mail = $(NET_LIBS) $(BUS_LIBS) -lpthread
# ctui-feeds: fetching over plugins/net's client, linked in (mbedtls:
# this binary's), on src/web's fetcher threads; `ctui-feeds watch` is a
# tray item and sends notifications (sd-bus)
APP_EXTRA_feeds = $(NET_CLIENT_SRC) src/base/bus.c src/app/tray.c
APP_CFLAGS_feeds = $(NET_CFLAGS)
APP_LIBS_feeds = $(NET_LIBS) $(BUS_LIBS) -lpthread
# ctui-git: GitHub READMEs' pictures over plugins/net's client, linked in
# (mbedtls: this binary's), on src/web's fetcher threads
APP_EXTRA_git = $(NET_CLIENT_SRC)
APP_CFLAGS_git = $(NET_CFLAGS)
APP_LIBS_git = $(NET_LIBS) -lpthread
# ctui-web: the net client (discovery, `sites check`) and the site registry
APP_EXTRA_web = $(NET_CLIENT_SRC) src/base/sites.c
APP_CFLAGS_web = $(NET_CFLAGS)
APP_LIBS_web = $(NET_LIBS) -lpthread
# ctui-qobuz: the API and the downloads over plugins/net's client, linked
# in (mbedtls: this binary's)
APP_EXTRA_qobuz = $(NET_CLIENT_SRC)
APP_CFLAGS_qobuz = $(NET_CFLAGS)
APP_LIBS_qobuz = $(NET_LIBS) -lpthread
# ctui-top: the machine's numbers, src/sys/ (the sysmon widget's too);
# `-w` a window on the desktop's ctui-host (ctui's link/hostwin.h), else, with
# ctui-host's tools, one of its own on ctui's painter (vk/host.h, the
# objects ctui-host links)
APP_EXTRA_top = $(wildcard src/sys/*.c)
ifeq ($(HAVE_HOST),1)
APP_EXTRA_top += $(HOST_GEN_C) src/base/kittyconf.c
APP_OBJ_top = $(HOST_OBJ)
APP_CFLAGS_top = -DTOP_HOST $(shell pkg-config --cflags $(HOST_PKGS))
APP_LIBS_top = $(shell pkg-config --libs $(HOST_PKGS)) -lwayland-client
endif
# ctui-photo: its engine is plugins/photo.so (ctui-rs), loaded at start;
# its worker thread; the clipboard (ctui-files' wlsel: a picture copied as
# PNG, one pasted as a new picture)
APP_EXTRA_photo = src/compositor/wlsel.c gen/ext-data-control-v1-protocol.c
APP_LIBS_photo = -lwayland-client -lpthread
# ctui-remote: the phone's HTTPS server (mutual TLS, static files, the
# front controller as CGI) on plugins/net's server side, linked in
# (mbedtls: this binary's)
APP_EXTRA_remote = $(NET_CLIENT_SRC) $(NET_SERVE_SRC)
APP_CFLAGS_remote = $(NET_CFLAGS)
APP_LIBS_remote = $(NET_LIBS) -lpthread

# `make COV=1 coverage`: the suites built with clang's source-based
# coverage, objects of their own (build/BUS-OPT-cov/), run, and what they
# ran reported per directory (tools/coverage.py; HTML: build/cov/html/).
# Every process the suites start writes its counts (the apps they spawn too)
COV ?=
ifneq ($(COV),)
CC = clang
# continuous (%c): the counters live in the file from the start, so a
# process killed at the end (the screens' harness SIGTERMs every app it ran) counts
CFLAGS += -fprofile-instr-generate -fcoverage-mapping -fprofile-continuous
export LLVM_PROFILE_FILE = $(CURDIR)/build/cov/raw/%c%p-%m.profraw
endif

# every source compiles once, into build/BUS-OPT/ (the same path under it;
# ctui, c-µdsp, c-serve and c-markup under ctui/, udsp/, serve/ and
# cmarkup/, wherever CTUI_DIR/UDSP_DIR/SERVE_DIR/MARKUP_DIR point), with -MMD's header dependencies;
# the binaries, plugins and tests only link. -fPIC: the plugins' objects are linked into the tests too (and
# the binaries are PIE anyway). Each directory compiles with its target's
# flags (OBJ_CFLAGS below).
B = build/$(BUS)$(OPT)$(if $(ARCH),-$(ARCH))$(if $(SAN),-san)$(if $(TSAN),-tsan)$(if $(FUZZ),-fuzz)$(if $(COV),-cov)
obj = $(patsubst %.c,$(B)/%.o,$(patsubst $(MARKUP_DIR)/markup/%,cmarkup/%,\
	$(patsubst $(SERVE_DIR)/src/%,serve/%,$(1))))
ctui_obj = $(patsubst $(CTUI_DIR)/%.c,$(B)/ctui/%.o,$(1))
udsp_obj = $(patsubst $(UDSP_DIR)/src/%.c,$(B)/udsp/%.o,$(1))
OBJ_FLAGS = $(CFLAGS) $(OBJ_CFLAGS) -fPIC -MMD -MP
# the protocol headers first: before the first build there are no .d
# files to say who includes them
GEN_H = $(filter %.h,$(GEN))

$(B)/%.o: %.c | $(GEN_H)
	@mkdir -p $(@D)
	$(CC) $(OBJ_FLAGS) -c -o $@ $<

$(B)/ctui/%.o: $(CTUI_DIR)/%.c
	@mkdir -p $(@D)
	$(CC) $(OBJ_FLAGS) -c -o $@ $<

$(B)/udsp/%.o: $(UDSP_DIR)/src/%.c
	@mkdir -p $(@D)
	$(CC) $(OBJ_FLAGS) -c -o $@ $<

$(B)/serve/%.o: $(SERVE_DIR)/src/%.c
	@mkdir -p $(@D)
	$(CC) $(OBJ_FLAGS) -c -o $@ $<

$(B)/cmarkup/%.o: $(MARKUP_DIR)/markup/%.c
	@mkdir -p $(@D)
	$(CC) $(OBJ_FLAGS) -c -o $@ $<

CTUI_OBJ = $(call ctui_obj,$(CTUI_SRC))
# ctui's pty harness (its tools/harness/): the screens runner and its
# fuzzer, nothing else
HARNESS_OBJ = $(call ctui_obj,$(wildcard $(CTUI_DIR)/tools/harness/*.c))
UDSP_OBJ = $(call udsp_obj,$(UDSP_SRC))

# ctui-host: ctui's painter and presenters, its Wayland surfaces (layer
# shell's glue from ctui's protocols/), the painter's shader and font
# generated under $(B)/host-gen/ (never inside ctui/), the lock's raster
HOST_CTUI_SRC = $(wildcard $(CTUI_DIR)/src/vk/*.c) $(CTUI_DIR)/src/wl/wl.c $(CTUI_DIR)/src/wl/dnd.c \
	$(CTUI_DIR)/src/wl/layer.c
HOST_XML = $(WL_PROTOCOLS)/stable/presentation-time/presentation-time.xml \
	$(WL_PROTOCOLS)/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml \
	$(CTUI_DIR)/protocols/wlr-layer-shell-unstable-v1.xml
HOST_NAMES = $(basename $(notdir $(HOST_XML)))
HOST_GEN_H = $(patsubst %,gen/%-client-protocol.h,$(HOST_NAMES))
HOST_GEN_C = $(patsubst %,gen/%-protocol.c,$(HOST_NAMES)) \
	gen/xdg-shell-protocol.c gen/fractional-scale-v1-protocol.c \
	gen/viewporter-protocol.c gen/cursor-shape-v1-protocol.c \
	gen/tablet-v2-protocol.c
HOST_OBJ = $(patsubst $(CTUI_DIR)/%.c,$(B)/ctui/%.o,$(HOST_CTUI_SRC))
HOST_GEN = $(B)/host-gen
HOST_SPV = $(HOST_GEN)/vk/shaders/cells.spv.h \
	$(HOST_GEN)/vk/shaders/cells_direct.spv.h
HOST_FONT = $(HOST_GEN)/vk/fonts/JetBrainsMono-Regular.ttf.h
APP_EXTRA_host = src/base/kittyconf.c plugins/lock/raster.c plugins/lock/emoji.c \
	$(HOST_GEN_C)
APP_OBJ_host = $(HOST_OBJ)
APP_CFLAGS_host = -Iplugins/lock $(shell pkg-config --cflags $(HOST_PKGS))
APP_LIBS_host = $(shell pkg-config --libs $(HOST_PKGS)) -lwayland-client
$(HOST_OBJ): OBJ_CFLAGS = -I$(HOST_GEN)/vk \
	$(shell pkg-config --cflags $(HOST_PKGS))
$(HOST_OBJ): $(HOST_GEN_H) $(HOST_SPV) $(HOST_FONT) \
	gen/xdg-shell-client-protocol.h gen/fractional-scale-v1-client-protocol.h \
	gen/viewporter-client-protocol.h gen/cursor-shape-v1-client-protocol.h \
	gen/tablet-v2-client-protocol.h
$(HOST_GEN)/vk/shaders/cells.spv.h: $(CTUI_DIR)/src/vk/shaders/cells.comp
	@mkdir -p $(@D)
	glslc --target-env=vulkan1.0 -O -mfmt=c -o $@ $<
# the painter into the swapchain's images (ctui's vk.h ctui_vk_set_direct())
$(HOST_GEN)/vk/shaders/cells_direct.spv.h: $(CTUI_DIR)/src/vk/shaders/cells.comp
	@mkdir -p $(@D)
	glslc --target-env=vulkan1.0 -O -mfmt=c -DDIRECT -o $@ $<
$(HOST_FONT): $(CTUI_DIR)/src/vk/fonts/JetBrainsMono-Regular.ttf
	@mkdir -p $(@D)
	xxd -i -n ctui_vk_font_ttf $< | sed 's/^unsigned/static const unsigned/' > $@
vpath %.xml $(dir $(HOST_XML))
.SECONDARY: $(HOST_GEN_C)

# the JavaScript engine (plugins/qjs/, web v2 set 4): quickjs-ng, vendored
# as the quickjs/ submodule (MIT + the Unicode License V3 for its tables:
# docs/third-party.md), only its engine files, built into qjs.so alone
# with its own flags (gnu11, its warnings its own business)
QJS_DIR = quickjs
ifeq ($(wildcard $(QJS_DIR)/quickjs.h),)
$(error $(QJS_DIR)/ is empty: run `git submodule update --init`)
endif
QJS_ENGINE = $(addprefix $(QJS_DIR)/,quickjs.c libregexp.c libunicode.c dtoa.c)
qjs_obj = $(patsubst $(QJS_DIR)/%.c,$(B)/qjs/%.o,$(1))
QJS_ENGINE_OBJ = $(call qjs_obj,$(QJS_ENGINE))
QJS_CFLAGS = -Iplugins/qjs -I$(QJS_DIR)
$(B)/qjs/%.o: $(QJS_DIR)/%.c
	@mkdir -p $(@D)
	$(CC) $(filter-out -Wall -Wextra -Wno-format-truncation -std=c11,$(CFLAGS)) \
		-std=gnu11 -D_GNU_SOURCE -w -fPIC -MMD -MP -c -o $@ $<

# quickjs.c is one file of 65k lines: compiled in one go it was most of a
# clean build's time, on one thread (notes/qjs-engine.md "The build"). gcc
# cuts it up itself: -flto stops after parsing, then the second step
# inlines across the whole file and compiles it in 32 parts at once, into
# an ordinary object. "auto" takes its threads from make's -j. clang has
# no such step and compiles it whole; so do -O0 (quick as it is, and for
# gdb) and `make QJS_LTO=`
CC_IS_GCC := $(shell $(CC) --version 2>/dev/null | grep -q 'Free Software' && echo 1)
QJS_LTO ?= $(if $(filter -O0,$(OPT)),,$(CC_IS_GCC))
ifneq ($(QJS_LTO),)
$(B)/qjs/quickjs.o: $(QJS_DIR)/quickjs.c
	@mkdir -p $(@D)
	$(CC) $(filter-out -Wall -Wextra -Wno-format-truncation -std=c11,$(CFLAGS)) \
		-std=gnu11 -D_GNU_SOURCE -w -fPIC -flto -MMD -MP -MT $@ -c -o $(@:.o=.lto.o) $<
	$(CC) $(filter-out -Wall -Wextra -Wno-format-truncation -std=c11,$(CFLAGS)) \
		-w -fPIC -flto=auto --param lto-partitions=32 -r -flinker-output=nolto-rel \
		-o $@ $(@:.o=.lto.o)
endif

# warnings past -Wall -Wextra that cost nothing here (session 189: none
# of them fired in ours or ctui's sources); gcc's duplicated-* only when
# CC is gcc. -Wshadow and -Wmissing-prototypes run in `make lint`, over
# our sources only (ctui has some of each)
WARN = -Wstrict-prototypes -Wold-style-definition -Wpointer-arith -Wundef \
	-Walloca -Wnested-externs \
	$(if $(CC_IS_GCC),-Wduplicated-cond -Wduplicated-branches)

.DEFAULT_GOAL := all
all: ctui-wm plugins/lock.so plugins/viz.so plugins/river.so plugins/wiz.so plugins/hidpp.so plugins/apex.so \
	plugins/shot.so plugins/archive.so plugins/vms.so plugins/net.so plugins/moz.so \
	plugins/img.so plugins/svg.so plugins/qjs.so plugins/meta.so $(APP_BINS) $(BIN)/screens $(BIN)/uinodes

ctui-wm: $(CTUI_OBJ) $(call obj,$(WM_SRC))
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# what an app hands the plugins it loads (not -rdynamic: the rest of it
# stays its own): ctui's json/json.c, for moz.so's pass slot (logins.json).
# Every app links all of APP_LIB (markup, web, look, ...); --gc-sections
# leaves out what it never reaches (the exports stay: they're roots)
APP_EXPORTS = -Wl,--export-dynamic-symbol='ctui_json_*' -Wl,--gc-sections

$(foreach a,$(APPS),$(eval $(B)/apps/$(a)/%.o: OBJ_CFLAGS = $$(APP_CFLAGS_$(a)) -Iapps/$(a)))

.SECONDEXPANSION:
$(APP_BINS): ctui-%: $(CTUI_OBJ) $(call obj,$(APP_LIB)) \
		$$(call obj,$$(wildcard apps/%/*.c apps/%/ui/*.c) $$(APP_EXTRA_$$*)) \
		$$(APP_OBJ_$$*)
	$(CC) $(CFLAGS) -o $@ $^ -lm $(APP_LIBS_$*) $(APP_EXPORTS)

# plugins/NAME/*.c -> plugins/NAME.so; plugin.c holds its vtable.
# -Bsymbolic: its calls to its own functions stay its own, whatever the
# binary exports
LOCK_SRC = $(filter-out plugins/lock/emoji.c,$(wildcard plugins/lock/*.c))
LOCK_HDR = $(wildcard plugins/lock/*.h)

$(B)/plugins/lock/%.o: OBJ_CFLAGS = $(LOCK_CFLAGS)
# the lock's emoji.c: ctui-host's alone (HarfBuzz stays out of lock.so,
# the WM and the other suites), and its own test's
$(B)/plugins/lock/emoji.o: OBJ_CFLAGS = $(LOCK_CFLAGS) $(HB_CFLAGS)
plugins/lock.so: $(call obj,$(LOCK_SRC) $(LOCK_GEN_C))
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^ $(LOCK_LIBS) -lwayland-client

VIZ_SRC = $(wildcard plugins/viz/*.c)
VIZ_HDR = $(wildcard plugins/viz/*.h)

$(B)/plugins/viz/%.o $(B)/udsp/%.o: OBJ_CFLAGS = $(VIZ_CFLAGS)
plugins/viz.so: $(call obj,$(VIZ_SRC)) $(UDSP_OBJ)
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^ $(VIZ_LIBS) -lm

# the WiZ lights plugin: plain UDP, nothing to link but libm
WIZ_SRC = $(wildcard plugins/wiz/*.c)
WIZ_HDR = $(wildcard plugins/wiz/*.h)

$(B)/plugins/wiz/%.o: OBJ_CFLAGS = -Iplugins/wiz
plugins/wiz.so: $(call obj,$(WIZ_SRC))
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^ -lm

# Logitech mice over HID++ (hidraw): nothing to link
HIDPP_SRC = $(wildcard plugins/hidpp/*.c)
HIDPP_HDR = $(wildcard plugins/hidpp/*.h)

$(B)/plugins/hidpp/%.o: OBJ_CFLAGS = -Iplugins/hidpp
plugins/hidpp.so: $(call obj,$(HIDPP_SRC))
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^

# the SteelSeries Apex Pro's OLED and colours (hidraw): nothing to link
APEX_SRC = $(wildcard plugins/apex/*.c)
APEX_HDR = $(wildcard plugins/apex/*.h)

$(B)/plugins/apex/%.o: OBJ_CFLAGS = -Iplugins/apex
plugins/apex.so: $(call obj,$(APEX_SRC))
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^

# the screenshot popup: nothing to link (grim and slurp do the capture)
SHOT_SRC = $(wildcard plugins/shot/*.c)
SHOT_HDR = $(wildcard plugins/shot/*.h)

$(B)/plugins/shot/%.o: OBJ_CFLAGS = -Iplugins/shot
plugins/shot.so: $(call obj,$(SHOT_SRC))
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^

# archives for ctui-files: libarchive, and what it pulls in (libcrypto,
# libxml2, ICU), only once an archive is opened
ARCH_SRC = $(wildcard plugins/archive/*.c)
ARCH_HDR = $(wildcard plugins/archive/*.h)

$(B)/plugins/archive/%.o: OBJ_CFLAGS = -Iplugins/archive
plugins/archive.so: $(call obj,$(ARCH_SRC))
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^ -larchive

# what a file says about itself, for ctui-files' search (plugins/meta/:
# audio tags, a picture's size, videos, notes, PDFs, fonts -- our own
# readers, zlib for PDF streams and WOFF tables; a photo's EXIF through
# pix, which it uses). ctui's JSON comes from the app (APP_EXPORTS)
META_SRC = $(wildcard plugins/meta/*.c)
META_HDR = $(wildcard plugins/meta/*.h)

$(B)/plugins/meta/%.o: OBJ_CFLAGS = -Iplugins/meta
plugins/meta.so: $(call obj,$(META_SRC))
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^ -lm -lz

# HTTP(S) with our own small client and server, c-serve (SERVE_DIR
# above; zlib for gzip'd replies): plugins/net/ is only the vtable over
# it. mbedtls 4 only in what talks to the net (the weather widget's
# fetch child), not in the zones. Its requests say they are ctui-wm
NET_PKGS = mbedtls mbedx509 tfpsacrypto zlib
NET_CFLAGS = -Iplugins/net -DCSERVE_HTTP_AGENT='"ctui-wm"' \
	$(shell pkg-config --cflags $(NET_PKGS))
NET_LIBS = $(shell pkg-config --libs $(NET_PKGS))
NET_SRC = plugins/net/plugin.c $(SERVE_SRC)
NET_HDR = $(wildcard $(SERVE_DIR)/src/*.h)
# the server side (listen.c, httpd.c: tools/mailsink; the static files
# and the CGI with it: ctui-remote) stays out of the clients: net.so,
# ctui-mail, ctui-feeds
NET_SERVE_SRC = $(addprefix $(SERVE_DIR)/src/,listen.c httpd.c static.c cgi.c \
	process.c log.c route.c)
NET_CLIENT_SRC = $(filter-out plugins/net/plugin.c $(NET_SERVE_SRC),$(NET_SRC))

$(B)/plugins/net/%.o $(B)/serve/%.o: OBJ_CFLAGS = $(NET_CFLAGS)
plugins/net.so: $(call obj,$(filter-out $(NET_SERVE_SRC),$(NET_SRC)))
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^ $(NET_LIBS)

# a Mozilla profile's key database (plugins/moz/): NSS only in what reads
# saved logins (ctui-mail), SQLite only in what reads bookmarks and history
# (ctui-web's import); logins.c and profile.c are linked by ctui-mail and
# the .so (the places slot hands out the finder, the pass slot reads
# logins.json with the binary's json/json.c: APP_EXPORTS)
MOZ_PKGS = nss sqlite3
MOZ_CFLAGS = -Iplugins/moz $(shell pkg-config --cflags $(MOZ_PKGS))
MOZ_LIBS = $(shell pkg-config --libs $(MOZ_PKGS))
MOZ_SRC = $(wildcard plugins/moz/*.c)
MOZ_HDR = $(wildcard plugins/moz/*.h)

$(B)/plugins/moz/%.o: OBJ_CFLAGS = $(MOZ_CFLAGS)
plugins/moz.so: $(call obj,plugins/moz/keydb.c plugins/moz/placesdb.c \
	plugins/moz/profile.c plugins/moz/logins.c plugins/moz/pass.c \
	plugins/moz/plugin.c src/xdg/ini.c src/base/fileread.c)
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^ $(MOZ_LIBS)

# a web page's pictures (plugins/img/): libpng, libjpeg-turbo, giflib,
# libwebp only in ctui-web, once a page with images is drawn in the look
IMG_PKGS = libpng libturbojpeg libwebp libwebpdemux
IMG_CFLAGS = -Iplugins/img $(shell pkg-config --cflags $(IMG_PKGS))
IMG_LIBS = $(shell pkg-config --libs $(IMG_PKGS)) -lgif
IMG_SRC = $(wildcard plugins/img/*.c)
IMG_HDR = $(wildcard plugins/img/*.h)

$(B)/plugins/img/%.o: OBJ_CFLAGS = $(IMG_CFLAGS)
plugins/img.so: $(call obj,$(IMG_SRC)) $(call ctui_obj,$(CTUI_DIR)/src/look/resample.c)
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^ $(IMG_LIBS)

# a page's scripts (plugins/qjs/): quickjs-ng (above) only in ctui-web,
# once a page's frame is let run its scripts
QJS_SRC = $(wildcard plugins/qjs/*.c)
$(B)/plugins/qjs/%.o: OBJ_CFLAGS = $(QJS_CFLAGS)
# prelude.js (the page as scripts see it), web.js (its network and
# addresses) ahead of it, built in as a C string (sed, not awk: gsub's
# backslashes differ between awks, busybox's on Alpine)
gen/qjs_prelude.h: plugins/qjs/web.js plugins/qjs/prelude.js Makefile
	@mkdir -p gen
	sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/' $(filter %.js,$^) > $@
$(B)/plugins/qjs/jsdom.o: gen/qjs_prelude.h
plugins/qjs.so: $(call obj,$(QJS_SRC)) $(QJS_ENGINE_OBJ)
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^ -lm

# a web page's SVG pictures (plugins/svg/): librsvg (cairo, glib, pango:
# ~12 MB) only in ctui-web, once a page has an SVG
SVG_PKGS = librsvg-2.0
SVG_CFLAGS = -Iplugins/svg $(shell pkg-config --cflags $(SVG_PKGS))
SVG_LIBS = $(shell pkg-config --libs $(SVG_PKGS)) -lm
SVG_SRC = $(wildcard plugins/svg/*.c)
SVG_HDR = $(wildcard plugins/svg/*.h)

$(B)/plugins/svg/%.o: OBJ_CFLAGS = $(SVG_CFLAGS)
plugins/svg.so: $(call obj,$(SVG_SRC))
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^ $(SVG_LIBS)

# ctui-rs (optional, ../ctui-rs: notes/rust-bridge.md): Rust crates behind
# a C ABI, built by its cargo into static libraries (Cargo.lock pins them).
# plugins/pix (lightcraft's codecs: TIFF, PSD, JPEG XL, RAW previews,
# metadata) only in ctui-web once img doesn't know a picture, and in
# ctui-files' thumbnail child. Without ctui-rs or cargo it's left out, its
# test too. Only ctui_wm_plugin is exported (--exclude-libs: each Rust
# plugin keeps its own std to itself); -z nodelete: Rust's threads (rayon's
# pool) outlive a dlclose, so the code stays mapped.
CTUI_RS_DIR ?= ../ctui-rs
HAVE_CTUI_RS := $(shell [ -f $(CTUI_RS_DIR)/Cargo.toml ] && command -v cargo >/dev/null && echo 1)
ifeq ($(HAVE_CTUI_RS),1)
RS_PLUGINS = plugins/pix.so plugins/photo.so
else
NO_TESTS += pix_plugin photo_plugin
# ctui-photo is nothing without its engine
NO_APPS += photo
endif
CTUI_RS_LIB = $(CTUI_RS_DIR)/target/release/libctuirs_
# cargo knows what's stale: asked every time (a no-op takes ~0.1 s)
$(CTUI_RS_LIB)%.a: FORCE
	cargo build --quiet --release --locked --manifest-path $(CTUI_RS_DIR)/Cargo.toml -p ctuirs-$*
FORCE:
.PHONY: FORCE
# (all's own line: a rule's prerequisites are read where it stands)
all: $(RS_PLUGINS)
RS_LDFLAGS = -shared -Wl,-Bsymbolic -Wl,--gc-sections -Wl,--exclude-libs,ALL -Wl,-z,nodelete

PIX_SRC = $(wildcard plugins/pix/*.c)
$(B)/plugins/pix/%.o: OBJ_CFLAGS = -I$(CTUI_RS_DIR)/include
plugins/pix.so: $(call obj,$(PIX_SRC)) $(CTUI_RS_LIB)pix.a
	$(CC) $(CFLAGS) $(RS_LDFLAGS) -o $@ $^ -lm -lpthread -ldl

# plugins/photo (ctui-photo's engine: lightcraft develop, photocraft
# filters and tools), loaded by ctui-photo only
PHOTO_SRC = $(wildcard plugins/photo/*.c)
$(B)/plugins/photo/%.o: OBJ_CFLAGS = -I$(CTUI_RS_DIR)/include
plugins/photo.so: $(call obj,$(PHOTO_SRC)) $(CTUI_RS_LIB)photo.a
	$(CC) $(CFLAGS) $(RS_LDFLAGS) -o $@ $^ -lm -lpthread -ldl

# the vms bar widget: libvirt, only in a zone that shows it
VMSW_SRC = $(wildcard plugins/vms/*.c)
VMSW_HDR = $(wildcard plugins/vms/*.h)

$(B)/plugins/vms/%.o: OBJ_CFLAGS = $(VMS_CFLAGS) -Iplugins/vms
plugins/vms.so: $(call obj,$(VMSW_SRC))
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^ $(VMS_LIBS)

RIVER_SRC = $(wildcard plugins/river/*.c)
RIVER_HDR = $(wildcard plugins/river/*.h)

# the frames' fractional scale + viewporter glue comes from the lock's
RIVER_SHARED = plugins/lock/raster.c gen/fractional-scale-v1-protocol.c \
	gen/viewporter-protocol.c src/base/fileread.c

$(B)/plugins/river/%.o: OBJ_CFLAGS = $(RIVER_CFLAGS)
plugins/river.so: $(call obj,$(RIVER_SRC) $(RIVER_SHARED) $(RIVER_GEN_C))
	$(CC) $(CFLAGS) -shared -Wl,-Bsymbolic -o $@ $^ $(RIVER_LIBS) -lwayland-client -lm

# tests/*.c against every source but main.c, the apps' ui/ and the
# plugins' vtables (the plugins' code linked in directly), with ctui's test
# driver
TEST_SRC = $(filter-out $(patsubst %,tests/%_test.c,$(NO_APPS) $(NO_TESTS)),$(wildcard tests/*.c))
TEST_BIN = $(patsubst tests/%.c,$(BIN)/test-%,$(TEST_SRC))
# `make test T=zone`: only the tests whose name has "zone" in it
TEST_RUN = $(if $(T),$(foreach t,$(TEST_BIN),\
	$(if $(findstring $(T),$(notdir $t)),$t)),$(TEST_BIN))
LIB_SRC = $(filter-out src/main.c,$(WM_SRC)) $(wildcard src/app/*.c src/webview/*.c) \
	$(wildcard src/markup/*.c) $(MARKUP_SRC) $(wildcard src/web/*.c) \
	$(filter-out $(patsubst %,apps/%/%,$(filter-out host,$(NO_APPS)) term),$(wildcard apps/*/*.c)) \
	$(filter-out plugins/lock/plugin.c,$(LOCK_SRC)) $(LOCK_GEN_C) \
	$(filter-out plugins/viz/plugin.c,$(VIZ_SRC)) $(UDSP_SRC) \
	$(filter-out plugins/river/plugin.c,$(RIVER_SRC)) $(RIVER_GEN_C) \
	$(filter-out plugins/wiz/plugin.c,$(WIZ_SRC)) \
	$(filter-out plugins/hidpp/plugin.c,$(HIDPP_SRC)) \
	$(filter-out plugins/apex/plugin.c,$(APEX_SRC)) \
	$(filter-out plugins/shot/plugin.c,$(SHOT_SRC)) \
	$(filter-out plugins/archive/plugin.c,$(ARCH_SRC)) \
	$(filter-out plugins/meta/plugin.c,$(META_SRC)) \
	$(filter-out plugins/net/plugin.c,$(NET_SRC)) \
	$(filter-out plugins/moz/plugin.c,$(MOZ_SRC)) \
	$(filter-out plugins/img/plugin.c,$(IMG_SRC)) \
	$(filter-out plugins/svg/plugin.c,$(SVG_SRC)) \
	$(filter-out plugins/vms/plugin.c,$(VMSW_SRC))
# c-µdsp's objects are udsp/'s
LIB_OBJ = $(call obj,$(filter-out $(UDSP_SRC),$(LIB_SRC))) $(UDSP_OBJ)

$(B)/tests/%.o: OBJ_CFLAGS = $(LOCK_CFLAGS) $(VIZ_CFLAGS) $(RIVER_CFLAGS) \
	-Iplugins/wiz -Iplugins/hidpp -Iplugins/apex -Iplugins/shot -Iplugins/archive \
	-Iplugins/meta -Iplugins/vms -Iapps $(VMS_CFLAGS) $(NET_CFLAGS) $(MOZ_CFLAGS) \
	$(IMG_CFLAGS) $(SVG_CFLAGS) $(AUDIO_CFLAGS) $(QJS_CFLAGS) -I$(CTUI_DIR)/tools
# the script engine only where scripts are tested (1 MB of it)
$(BIN)/test-scripts_test $(BIN)/test-pagescripts_test $(BIN)/fuzz-scripts: $(call obj,plugins/qjs/jsdom.c) \
	$(QJS_ENGINE_OBJ)
$(BIN)/test-%: $(B)/tests/%.o $(CTUI_OBJ) $(LIB_OBJ)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS) $(LOCK_LIBS) $(VIZ_LIBS) $(RIVER_LIBS) \
		$(VMS_LIBS) -larchive $(NET_LIBS) $(MOZ_LIBS) $(IMG_LIBS) $(SVG_LIBS) \
		$(AUDIO_LIBS)

# the fuzzers link like the tests (every parser in reach); FUZZ=1 only
$(B)/tools/fuzz/%.o: OBJ_CFLAGS = $(LOCK_CFLAGS) $(VIZ_CFLAGS) $(RIVER_CFLAGS) \
	-Iplugins/lock -Iplugins/river -Iplugins/wiz -Iplugins/hidpp -Iplugins/apex \
	-Iplugins/archive -Iplugins/meta -Iapps $(VMS_CFLAGS) $(NET_CFLAGS) \
	$(MOZ_CFLAGS) $(IMG_CFLAGS) $(SVG_CFLAGS) $(QJS_CFLAGS) -I$(CTUI_DIR)/tools
$(BIN)/fuzz-vt: $(HARNESS_OBJ)
$(BIN)/fuzz-termctl: $(call obj,apps/term/termmux.c apps/term/termctl.c)
$(BIN)/fuzz-osc22: $(call obj,apps/term/osc22.c)
$(BIN)/fuzz-look: $(call obj,apps/term/osc72.c)
$(BIN)/fuzz-termdnd: $(call obj,apps/term/osc72.c apps/term/termdnd.c)
$(BIN)/fuzz-%: $(B)/tools/fuzz/%.o $(CTUI_OBJ) $(LIB_OBJ)
	@mkdir -p $(@D)
	@[ -n "$(FUZZ)" ] || { echo "fuzzers build with FUZZ=1"; exit 1; }
	$(CC) $(CFLAGS) -fsanitize=fuzzer -o $@ $^ $(LDLIBS) $(LOCK_LIBS) \
		$(VIZ_LIBS) $(RIVER_LIBS) $(VMS_LIBS) -larchive $(NET_LIBS) $(MOZ_LIBS) \
		$(IMG_LIBS) $(SVG_LIBS) $(AUDIO_LIBS)

fuzz: $(FUZZ_BIN)

# the apps' screens as C cases (tools/screens/*.c, run by tools/screens.py)
SCREENS_SRC = $(wildcard tools/screens/*.c)
$(B)/tools/screens/%.o: OBJ_CFLAGS = -I$(CTUI_DIR)/tools
$(BIN)/screens: $(call obj,$(SCREENS_SRC)) $(HARNESS_OBJ) $(CTUI_OBJ)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $^ -lm

# the nodes' daemon end for scripts: the -kitty screens (tools/uinodes.c)
$(B)/tools/uinodes.o: OBJ_CFLAGS = -I$(CTUI_DIR)/tools
$(BIN)/uinodes: $(call obj,tools/uinodes.c) \
		$(call ctui_obj,$(CTUI_DIR)/tools/harness/hnodes.c) $(CTUI_OBJ)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -Wl,--gc-sections -o $@ $^ -lm

.PHONY: fuzz

# the loader and the zones against the real plugins
$(BIN)/test-plugin_test $(BIN)/test-zone_test: plugins/lock.so plugins/viz.so plugins/river.so \
		plugins/wiz.so
# plugins using plugins: fakes, one source built per name (tests/plugins/fake.c)
FAKE_PLUGINS = $(patsubst %,$(BIN)/fakeplug/%.so,chain_a chain_b chain_c needs_gone \
	deep_fail cyc_a cyc_b)
# config.h too: the ABI stamp carries sizeof(CTUI_WM_CONFIG)
$(BIN)/fakeplug/%.so: tests/plugins/fake.c src/base/plugin.h src/base/config.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -fPIC -shared -Wl,-Bsymbolic -DFAKE_$* -o $@ $<
$(BIN)/test-plugin_test: $(FAKE_PLUGINS)
$(BIN)/test-zonerun_test: plugins/vms.so
# the binary it runs (order-only: not linked in)
$(BIN)/test-nodefs_mount_test: | ctui-nodefs
$(BIN)/test-pix_plugin_test: plugins/pix.so
$(BIN)/test-files_search_test: plugins/meta.so
$(BIN)/test-files_form_test: plugins/meta.so
$(BIN)/test-files_index_test: plugins/meta.so
$(BIN)/test-files_tags_test: plugins/meta.so
$(BIN)/test-photo_plugin_test: plugins/photo.so
# libghostty-vt in ctui-term's own test only
$(BIN)/test-term_test: $(call obj,$(wildcard apps/term/*.c)) $(GHOSTTY_VT_LIB)
# ctui-term's multiplexer: pure, so built without libghostty too
$(BIN)/test-termmux_test: $(call obj,apps/term/termmux.c apps/term/termctl.c)
# the colour emoji (plugins/lock/emoji.c): HarfBuzz in this suite alone
$(BIN)/test-emoji_test: $(call obj,plugins/lock/emoji.c)
$(BIN)/test-emoji_test: LDLIBS += $(HB_LIBS)
# its drag and drop (OSC 72): pure too
$(BIN)/test-termdnd_test: $(call obj,apps/term/osc72.c apps/term/termdnd.c)

# the suites side by side (they share nothing: scratch dirs of their own),
# a line each, a failed one's whole output (tools/run_tests.sh); every
# suite's output in build/test/. TEST_JOBS=1: one after the other
TEST_JOBS ?= $(shell nproc)
test: $(TEST_RUN)
	@tools/run_tests.sh $(TEST_JOBS) $(TEST_RUN)

# the tests under valgrind's memcheck (reads of uninitialised memory: what
# ASan doesn't see), four at a time, each one's report in
# build/valgrind/TEST.log; the plain build (no SAN). Arch's glibc is
# stripped: valgrind needs its symbols from debuginfod (/etc/debuginfod)
VALGRIND = valgrind -q --error-exitcode=99 --leak-check=no --track-origins=yes
# the whole tree on musl (Alpine edge, BUS=basu) in a root of its own,
# warning-free, its suites run there (tools/musl-check; no root, no VM)
musl-check:
	tools/musl-check
.PHONY: musl-check

# the suites built, not run (tools/musl-check)
tests: $(TEST_BIN)
.PHONY: tests

test-valgrind: $(TEST_BIN)
	@mkdir -p build/valgrind
	@export CTUI_WM_TEST_VALGRIND=1 DEBUGINFOD_URLS="$${DEBUGINFOD_URLS:-$$(cat \
		/etc/debuginfod/*.urls 2>/dev/null | tr '\n' ' ')}"; \
	echo $(notdir $(TEST_BIN)) | tr ' ' '\n' | xargs -P4 -I{} sh -c \
		'$(VALGRIND) --log-file=build/valgrind/{}.log $(BIN)/{} \
			> build/valgrind/{}.out 2>&1 || echo "{}: see build/valgrind/{}.log"' \
		| tee build/valgrind/failed; [ ! -s build/valgrind/failed ]

clean:
	rm -f ctui-wm plugins/*.so $(TEST_BIN) $(APP_BINS) $(FUZZ_BIN)
	rm -rf gen build

# the binaries sit outside build/BUS-OPT/: another BUS or OPT than last
# time removes them, or older objects of the new flavour wouldn't relink.
# The fuzzers keep a flavour of their own: a fuzz build and a plain one
# leave each other's binaries alone (fuzz.py's workers rerun theirs)
LINKED = ctui-wm plugins/*.so $(BIN)/fakeplug/*.so $(TEST_BIN) $(APP_BINS) tools/wavebench tools/vizbench tools/nodebench
ifeq ($(filter clean,$(MAKECMDGOALS)),)
ifeq ($(FUZZ),)
$(shell mkdir -p build; [ "$$(cat build/flavour 2>/dev/null)" = "$(B)" ] || \
	{ rm -f $(LINKED); echo "$(B)" > build/flavour; })
else
$(shell mkdir -p build; [ "$$(cat build/flavour-fuzz 2>/dev/null)" = "$(B)" ] || \
	{ rm -f $(FUZZ_BIN); echo "$(B)" > build/flavour-fuzz; })
endif
endif

.PHONY: all clean test test-valgrind

# clangd's (and clang-tidy's) compile database: every source with its
# target's flags, from a dry run of the whole build (tools/lint.py); the
# directories as prerequisites: a source added or removed changes theirs
TOOLS = tools/wlclip_tool tools/vptr tools/vkbd tools/wavebench tools/vizbench tools/wlshot \
	tools/kitty_rc_live tools/mailsink tools/nodebench
compile_commands.json: Makefile $(wildcard src src/*/ apps/*/ apps/*/ui/ plugins/*/) tests tools tools/fuzz
	$(MAKE) --no-print-directory -nB all test $(TOOLS) $(FUZZ_BIN) | \
		tools/lint.py compdb --cc '$(CC)' > $@.tmp && mv $@.tmp $@

# clang's static analyzer, clang-tidy and cppcheck over our sources,
# against tools/lint-baseline.txt (only new findings fail; tools/lint.py
# --help); then the include graph against the layering (tools/deps.py
# --help)
lint: compile_commands.json
	tools/lint.py
	tools/deps.py
	@if command -v clang-format >/dev/null; then \
		clang-format --dry-run -Werror $(FMT_SRC) && echo "clang-format: clean"; \
	else echo "clang-format: not installed, skipped"; fi
	@if command -v ruff >/dev/null; then \
		ruff check --quiet $(PY_SRC) && echo "ruff: clean"; \
	else echo "ruff: not installed, skipped"; fi
	@if command -v shellcheck >/dev/null; then \
		shellcheck -S warning $(SH_SRC) && echo "shellcheck: clean"; \
	else echo "shellcheck: not installed, skipped"; fi
	@if [ -x remote/vendor/bin/phpstan ]; then \
		cd remote && vendor/bin/phpstan analyse -c phpstan.neon.dist --no-progress --error-format=raw \
			&& echo "phpstan: clean"; \
	else echo "phpstan: remote/vendor/ missing (composer install there), skipped"; fi

# ctui's style (.clang-format, a copy of ctui's): `make format` rewrites
# our sources in place (not ctui/, c-udsp/, gen/, contrib/); lint fails
# on a file that isn't. A block drawn to scale sits between
# "// clang-format off" and "// clang-format on". Without git (a release's
# archive) every file there is
FMT_SRC = $(wildcard $(filter src/% apps/% plugins/% tests/% tools/%,\
	$(shell git ls-files -co --exclude-standard '*.c' '*.h' 2>/dev/null || \
		find src apps plugins tests tools -name '*.[ch]')))
format:
	clang-format -i $(FMT_SRC)

# the tools' other languages: Python (ruff, ruff.toml), POSIX sh
# (shellcheck; the zsh scripts aren't its: tools/screens/), the remote's PHP
# (phpstan, remote/phpstan.neon.dist); each skipped when not installed
SCRIPTS = $(filter-out %.c %.h %.md %.txt %.json %.supp %.php %.png %.html %.pyc,\
	$(shell git ls-files -co --exclude-standard tools contrib remote/tools 2>/dev/null || \
		find tools contrib remote/tools -type f))
# a script's language by its first line
shebang = $(shell awk 'FNR == 1 && /^\#!$(1)/ { print FILENAME } { nextfile }' \
	$(SCRIPTS) 2>/dev/null)
PY_SRC = $(sort $(filter %.py,$(SCRIPTS)) $(call shebang,\/usr\/bin\/env python3))
SH_SRC = $(call shebang,\/bin\/(ba)?sh)

.PHONY: lint format

# what a commit of C changes needs (CLAUDE.md "Build / test"): the suites
# under ASan+UBSan, then under ThreadSanitizer, then the plain -O2 build
# (gcc's -O2-only warnings), its suites and lint -- the plain build last,
# so ./ctui-wm and the plugins aren't left sanitized. T=NAME narrows the
# test runs
check:
	$(MAKE) --no-print-directory -j$(shell nproc) SAN=1 TSAN= test
	$(MAKE) --no-print-directory -j$(shell nproc) SAN= TSAN=1 test
	$(MAKE) --no-print-directory -j$(shell nproc) SAN= TSAN= all test
	$(MAKE) --no-print-directory SAN= TSAN= lint

.PHONY: check

# the suites' coverage (COV=1 above): T=NAME narrows the run (the report
# then shows what those suites reach); `tools/coverage.py --help` for more.
# SCREENS=1 also plays the apps' screen scripts (tools/screens.py --just,
# minutes: the apps' ui/ only they reach), SCREENS=--no-kitty without the
# ones needing sway
coverage: all $(TEST_RUN) $(if $(SCREENS),tools/vptr tools/vkbd tools/mailsink)
	@[ -n "$(COV)" ] || { echo "coverage builds with COV=1"; exit 1; }
	rm -rf build/cov/raw
	-@tools/run_tests.sh $(TEST_JOBS) $(TEST_RUN) | tail -n 1
	$(if $(SCREENS),-tools/screens.py --just $(filter-out 1,$(SCREENS)))
	tools/coverage.py --html $(TEST_RUN) ctui-wm $(APP_BINS) plugins/*.so

.PHONY: coverage

-include $(shell find $(B) -name '*.d' 2>/dev/null)

PREFIX ?= $(HOME)/.local
UNIT_DIR ?= $(HOME)/.config/systemd/user
DOC_DIR = $(PREFIX)/share/doc/ctui-wm

# the binary and its plugins, the unit, the session switch, the wlroots session starter
# (ctui-wm-start + its target), the manual (`ctui-wm docs`) and
# its launcher entry, the built-in apps (ctui-NAME, contrib/ctui-NAME.desktop),
# the file chooser portal's backend file (inert until portals.conf picks it).
# The config isn't touched (docs/getting-started.md).
install: ctui-wm plugins/lock.so plugins/viz.so plugins/river.so plugins/wiz.so plugins/hidpp.so plugins/apex.so \
	plugins/shot.so plugins/archive.so plugins/vms.so plugins/net.so plugins/moz.so \
	plugins/img.so plugins/svg.so plugins/qjs.so plugins/meta.so $(RS_PLUGINS) $(APP_BINS)
	install -Dm755 ctui-wm $(PREFIX)/bin/ctui-wm
	install -Dm755 plugins/lock.so $(PREFIX)/lib/ctui-wm/lock.so
	install -Dm755 plugins/viz.so $(PREFIX)/lib/ctui-wm/viz.so
	install -Dm755 plugins/river.so $(PREFIX)/lib/ctui-wm/river.so
	install -Dm755 plugins/wiz.so $(PREFIX)/lib/ctui-wm/wiz.so
	install -Dm755 plugins/hidpp.so $(PREFIX)/lib/ctui-wm/hidpp.so
	install -Dm755 plugins/apex.so $(PREFIX)/lib/ctui-wm/apex.so
	install -Dm755 plugins/shot.so $(PREFIX)/lib/ctui-wm/shot.so
	install -Dm755 plugins/archive.so $(PREFIX)/lib/ctui-wm/archive.so
	install -Dm755 plugins/net.so $(PREFIX)/lib/ctui-wm/net.so
	install -Dm755 plugins/moz.so $(PREFIX)/lib/ctui-wm/moz.so
	install -Dm755 plugins/img.so $(PREFIX)/lib/ctui-wm/img.so
	install -Dm755 plugins/svg.so $(PREFIX)/lib/ctui-wm/svg.so
	install -Dm755 plugins/qjs.so $(PREFIX)/lib/ctui-wm/qjs.so
	install -Dm755 plugins/meta.so $(PREFIX)/lib/ctui-wm/meta.so
	$(foreach p,$(RS_PLUGINS),install -Dm755 $(p) $(PREFIX)/lib/ctui-wm/$(notdir $(p));)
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
		{ [ ! -f contrib/$$a.desktop ] || install -Dm644 contrib/$$a.desktop \
			$(PREFIX)/share/applications/$$a.desktop; } || exit 1; \
	done
	install -Dm644 data/sites.json $(PREFIX)/share/ctui-wm/sites.json
	rm -rf $(DOC_DIR)
	install -Dm644 -t $(DOC_DIR) docs/*.md config.example.json
	# the vendored engine's notices (docs/third-party.md)
	install -Dm644 $(QJS_DIR)/LICENSE $(DOC_DIR)/third-party/quickjs-ng.LICENSE
	sed -n '/^UNICODE LICENSE V3/,/^\*\//p' $(QJS_DIR)/libunicode-table.h \
		| install -Dm644 /dev/stdin $(DOC_DIR)/third-party/unicode.LICENSE

.PHONY: install

# the lock screen's PAM service (contrib/pam.d/ctui-wm-lock): needs root,
# `sudo make install-pam`. Without it `ctui-wm lock` refuses to lock.
PAM_DIR ?= /etc/pam.d
install-pam:
	install -Dm644 contrib/pam.d/ctui-wm-lock $(DESTDIR)$(PAM_DIR)/ctui-wm-lock

.PHONY: install-pam

# the watchers' XDG autostart entries (contrib/ctui-NAME-watch.desktop) with
# Exec= pointing at the installed binary: systemd's autostart generator looks
# a bare name up in /usr/local/bin:/usr/bin only, so one in ~/.local/bin would
# be skipped at login. `make install-autostart WATCHERS=ctui-mail` for one.
AUTOSTART_DIR ?= $(HOME)/.config/autostart
WATCHERS ?= ctui-mail ctui-feeds
install-autostart:
	mkdir -p $(AUTOSTART_DIR)
	for a in $(WATCHERS); do \
		sed -e '/^#/d' -e "s|^Exec=$$a |Exec=$(PREFIX)/bin/$$a |" \
			contrib/$$a-watch.desktop > $(AUTOSTART_DIR)/$$a-watch.desktop \
			|| exit 1; \
	done

.PHONY: install-autostart

# a wl-copy/wl-paste stand-in for testing the clipboard (tools/wlclip_tool.c)
tools/wlclip_tool: tools/wlclip_tool.c $(GEN)
	$(CC) $(CFLAGS) -o $@ $< gen/ext-data-control-v1-protocol.c -lwayland-client

# a pointer drag (or click) in a headless/nested compositor (tools/vptr.c)
tools/vptr: tools/vptr.c gen/wlr-virtual-pointer-unstable-v1-client-protocol.h \
		gen/wlr-virtual-pointer-unstable-v1-protocol.c
	$(CC) $(CFLAGS) -o $@ $< gen/wlr-virtual-pointer-unstable-v1-protocol.c \
		-lwayland-client

# keys, chords and held modifiers in a headless/nested compositor
# (tools/vkbd.c)
tools/vkbd: tools/vkbd.c gen/virtual-keyboard-unstable-v1-client-protocol.h \
		gen/virtual-keyboard-unstable-v1-protocol.c
	$(CC) $(CFLAGS) -o $@ $< gen/virtual-keyboard-unstable-v1-protocol.c \
		$(shell pkg-config --cflags --libs xkbcommon) -lwayland-client

# every remote-control command against a real kitty
# (tools/check_kitty_rc.py runs it)
tools/kitty_rc_live: tools/kitty_rc_live.c src/base/kittyctl.c \
		src/base/config.c src/base/fileread.c $(CTUI_SRC)
	$(CC) $(CFLAGS) -o $@ $^ -lm

# a dev mail server: SMTP in, the caught mails over HTTP (tools/mailsink.c;
# ctui-mail's sending against nothing real), on plugins/net's server side
tools/mailsink: tools/mailsink.c $(NET_CLIENT_SRC) $(NET_SERVE_SRC) \
		apps/mail/b64.c $(CTUI_SRC)
	$(CC) $(CFLAGS) $(NET_CFLAGS) -Iapps/mail -o $@ $^ $(NET_LIBS) -lpthread -lm

# one ctui-audio waveform redraw on a long take, stage by stage
# (tools/wavebench.c)
tools/wavebench: tools/wavebench.c $(CTUI_SRC) $(UDSP_SRC)
	$(CC) $(CFLAGS) -I$(UDSP_DIR)/src -o $@ $^ -lm

# control nodes measured against a scratch ctui-nodefs (tools/nodebench.c;
# notes/nodes.md n4)
tools/nodebench: tools/nodebench.c $(CTUI_SRC)
	$(CC) $(CFLAGS) -o $@ $^ -lm

# the visualizer's frames: CPU per second at its frame rate (tools/vizbench.c)
tools/vizbench: tools/vizbench.c plugins/viz/vizview.c plugins/viz/pwcap.c \
		plugins/viz/pwgraph.c \
		$(CTUI_SRC) $(UDSP_SRC)
	$(CC) $(CFLAGS) $(VIZ_CFLAGS) -o $@ $^ $(VIZ_LIBS) -lm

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

# the headers only these tools have: all and test don't make them, and lint
# reads the tools too
lint: $(patsubst %,gen/%-client-protocol.h,$(SHOT_NAMES) \
	wlr-virtual-pointer-unstable-v1 virtual-keyboard-unstable-v1)
