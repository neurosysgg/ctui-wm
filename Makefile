CC = cc
CTUI_DIR = ../ctui
CFLAGS = -Wall -Wextra -std=c11 -I$(CTUI_DIR)/src -Isrc -g
LDLIBS = -lm

CTUI_SRC = $(wildcard $(CTUI_DIR)/src/*.c $(CTUI_DIR)/src/core/*.c $(CTUI_DIR)/src/widgets/*.c)
CTUI_HDR = $(wildcard $(CTUI_DIR)/src/*.h $(CTUI_DIR)/src/core/*.h $(CTUI_DIR)/src/widgets/*.h)
WM_SRC = $(wildcard src/*.c src/widgets/*.c)
WM_HDR = $(wildcard src/*.h src/widgets/*.h)

.DEFAULT_GOAL := ctui-wm

ctui-wm: $(CTUI_SRC) $(CTUI_HDR) $(WM_SRC) $(WM_HDR)
	$(CC) $(CFLAGS) -o ctui-wm $(CTUI_SRC) $(WM_SRC) $(LDLIBS)

clean:
	rm -f ctui-wm

.PHONY: clean

PREFIX ?= $(HOME)/.local
UNIT_DIR ?= $(HOME)/.config/systemd/user

install: ctui-wm
	install -Dm755 ctui-wm $(PREFIX)/bin/ctui-wm
	install -Dm644 contrib/ctui-wm.service $(UNIT_DIR)/ctui-wm.service

.PHONY: install
