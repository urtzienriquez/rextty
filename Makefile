# rextty: Ghostty with sessions, a Rex client: a window of its own, or in your terminal (rextty --tui).
#
#   make            the program (build/rextty)
#   make debug      its debug build (build/rextty-debug), with AddressSanitizer and UBSan
#   make test       the unit tests (with the sanitizers)
#   make install    to $(PREFIX)/bin
#
# The program is one translation unit (a unity build, see CLAUDE.md): src/apps/main.c includes src/rextty.c,
# which includes every module, then both front ends. A build is one compiler call.
#
# libghostty-vt is a pinned release (https://lib.ghostty.org/vt/), downloaded once, checked against its
# SHA-256 and built with Zig 0.17 into vendor/libghostty-vt (with its own Zig cache, removed after the build).
# `make VT=$$HOME/.local` uses one installed already (its include/ and lib/libghostty-vt.a).

PREFIX  ?= $(HOME)/.local
VT_VERSION := 1.1.0
VT_SHA256  := e6bc7f1299b57c74c61fbf8d8a05cc102974d0a848731dae568bb7a362eee570
VT_DIR     := vendor/libghostty-vt
VT_TAR     := $(VT_DIR)/libghostty-vt-$(VT_VERSION).tar.gz
VT      ?= $(VT_DIR)/out
LUAJIT  := vendor/luajit/src

CC       ?= cc
WARN     := -Wall -Wextra -Wshadow -Wno-unused-parameter -Wformat=2 -Wvla -Werror=implicit-function-declaration
CFLAGS   ?= -O2 -g
# (a bug in the C code that writes past a buffer, or over a function's address, ends the program instead of running on)
HARDEN   := -fstack-protector-strong -fstack-clash-protection -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3 -ftrivial-auto-var-init=zero \
            -fPIE -pie -Wl,-z,relro,-z,now
DEBUG    := -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined
CPPFLAGS += -I$(VT)/include -I$(LUAJIT) $(shell pkg-config --cflags openssl) -DGHOSTTY_STATIC -D_GNU_SOURCE
LIBS     := $(VT)/lib/libghostty-vt.a $(LUAJIT)/libluajit.a $(shell pkg-config --libs openssl) -lpng -lz -lm -ldl
DEPS     := $(VT)/lib/libghostty-vt.a $(LUAJIT)/libluajit.a

GUI_PKGS   := gtk4 epoxy freetype2 harfbuzz fontconfig
GUI_CFLAGS  = $(shell pkg-config --cflags $(GUI_PKGS))
GUI_LIBS    = $(shell pkg-config --libs $(GUI_PKGS))

HELP_PAGES := src/help/help_pages.h
SOURCES := $(sort $(shell find src -name '*.[ch]') $(HELP_PAGES))
TESTS   := json keys rexkey keyenc fuzzy pane themes saved keymap help tutor scripting address commands marks focus font watch walk hidden edit hostile tui

all: build/rextty
debug: build/rextty-debug

# libghostty-vt, from its release tarball (a GitHub tag archive builds the Ghostty app instead)
$(VT_DIR)/out/lib/libghostty-vt.a:
	@mkdir -p $(VT_DIR)
	test -f $(VT_TAR) || (curl -fL -o $(VT_TAR).part https://release.files.ghostty.org/libghostty-vt/$(VT_VERSION)/libghostty-vt-$(VT_VERSION).tar.gz \
		&& mv $(VT_TAR).part $(VT_TAR))
	echo "$(VT_SHA256)  $(VT_TAR)" | sha256sum -c -
	tar -xzf $(VT_TAR) -C $(VT_DIR)
	cd $(VT_DIR)/libghostty-vt-$(VT_VERSION) && ZIG_GLOBAL_CACHE_DIR=$(abspath $(VT_DIR))/zig-cache \
		ZIG_LOCAL_CACHE_DIR=$(abspath $(VT_DIR))/zig-cache zig build -Doptimize=ReleaseFast --prefix $(abspath $(VT_DIR))/out
	rm -rf $(VT_DIR)/zig-cache $(VT_DIR)/libghostty-vt-$(VT_VERSION) # (half a gigabyte, needed only to build it again)

# LuaJIT, built with its own Makefile (as Neovim does)
$(LUAJIT)/libluajit.a:
	$(MAKE) -C $(LUAJIT) libluajit.a BUILDMODE=static

build/rextty: $(SOURCES) $(DEPS) | build
	$(CC) -std=c11 $(WARN) $(HARDEN) $(CFLAGS) $(CPPFLAGS) $(GUI_CFLAGS) -o $@ src/apps/main.c $(LDFLAGS) $(GUI_LIBS) $(LIBS)

build/rextty-debug: $(SOURCES) $(DEPS) | build
	$(CC) -std=c11 $(WARN) $(DEBUG) $(CPPFLAGS) $(GUI_CFLAGS) -o $@ src/apps/main.c $(LDFLAGS) $(GUI_LIBS) $(LIBS)

build:
	@mkdir -p build

# the help's pages (doc/*.txt), compiled in
$(HELP_PAGES): $(wildcard doc/*.txt) tools/gen_help.py
	python3 tools/gen_help.py doc > $@.tmp && mv $@.tmp $@

install: build/rextty
	install -Dm755 build/rextty $(PREFIX)/bin/rextty

clean:
	rm -rf build

distclean: clean
	$(MAKE) -C $(LUAJIT) clean
	rm -rf $(VT_DIR)

# unit tests: each includes the whole shared program (src/rextty.c) and tests part of it, so the
# functions it does not call are expected to be unused
test: $(TESTS:%=build/%_test)
	@for t in $(TESTS); do ./build/$${t}_test || exit 1; done

build/%_test: tests/%_test.c tests/frontend_none.c $(SOURCES) $(DEPS) | build
	$(CC) -std=c11 $(WARN) -Wno-unused-function $(DEBUG) $(CPPFLAGS) -o $@ $< $(LDFLAGS) $(LIBS)

# (font: the window's own code)
build/font_test: CPPFLAGS += $(GUI_CFLAGS)
build/font_test: LIBS += $(GUI_LIBS)

.PHONY: all debug test install clean distclean
