# AetherOS userland
# SPDX-License-Identifier: GPL-3.0-or-later
#
#   make          libaether.a, libaether.so and the programs
#   make test     unit tests
#   make DESTDIR=... install

CC      ?= cc
CFLAGS  ?= -O2 -g
CFLAGS  += -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -fPIC -Iinclude -pthread
LDFLAGS ?=
# libaether's graphics: FreeType renders, HarfBuzz shapes
FONTPKG := freetype2 harfbuzz
FONTCFLAGS := $(shell pkg-config --cflags $(FONTPKG))
GFXLIBS := $(shell pkg-config --libs $(FONTPKG))

BUILD   := build
LIBSRC  := $(wildcard lib/*.c)
LIBOBJ  := $(LIBSRC:%.c=$(BUILD)/%.o)
TESTS   := $(patsubst tests/%.c,$(BUILD)/tests/%,$(wildcard tests/*.c))

CMDS    := $(patsubst c/%.c,$(BUILD)/C/%,$(wildcard c/*.c))
SYSPROGS := $(patsubst system/%.c,$(BUILD)/System/%,$(wildcard system/*.c))
PREFSPROGS := $(patsubst prefs/%.c,$(BUILD)/Prefs/%,$(wildcard prefs/*.c))
TOOLPROGS := $(patsubst tools/%.c,$(BUILD)/Tools/%,$(wildcard tools/*.c))
UTILPROGS := $(patsubst utilities/%.c,$(BUILD)/Utilities/%,$(wildcard utilities/*.c))
PROGS   := $(BUILD)/init/aether-init $(CMDS) $(BUILD)/System/aether-display $(SYSPROGS) $(PREFSPROGS) $(TOOLPROGS) $(UTILPROGS)

DISPSRC := $(wildcard display/*.c)
DISPPKG := libdrm libinput libudev xkbcommon
.DEFAULT_GOAL := all

$(BUILD)/System/aether-display: $(DISPSRC) display/display.h lib/display_proto.h $(BUILD)/libaether.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(shell pkg-config --cflags $(DISPPKG)) $(DISPSRC) -o $@ $(BUILD)/libaether.a $(shell pkg-config --libs $(DISPPKG)) $(GFXLIBS) $(LDFLAGS)

all: $(BUILD)/libaether.a $(BUILD)/libaether.so $(PROGS)

# process 1: static libaether, glibc from the initramfs
$(BUILD)/init/aether-init: init/aether-init.c $(BUILD)/libaether.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -std=gnu11 $< -o $@ $(BUILD)/libaether.a -ldl $(LDFLAGS)

$(BUILD)/%.o: %.c $(wildcard include/aether/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/lib/font_ft.o: CFLAGS += $(FONTCFLAGS)

$(BUILD)/libaether.a: $(LIBOBJ)
	ar rcs $@ $^

$(BUILD)/libaether.so: $(LIBOBJ)
	$(CC) -shared -Wl,-soname,libaether.so.0 -o $@ $^ $(GFXLIBS) $(LDFLAGS)

# SYS:System programs
$(BUILD)/System/%: system/%.c $(BUILD)/libaether.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $< -o $@ $(BUILD)/libaether.a $(GFXLIBS) $(LDFLAGS)

# SYS:Prefs programs
$(BUILD)/Prefs/%: prefs/%.c prefs/prefsui.h $(BUILD)/libaether.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $< -o $@ $(BUILD)/libaether.a $(GFXLIBS) $(LDFLAGS)

# SYS:Tools and SYS:Utilities programs
$(BUILD)/Tools/%: tools/%.c $(BUILD)/libaether.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $< -o $@ $(BUILD)/libaether.a $(GFXLIBS) $(LDFLAGS)

$(BUILD)/Utilities/%: utilities/%.c $(BUILD)/libaether.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Ithird_party/stb $< -o $@ $(BUILD)/libaether.a $(GFXLIBS) -lm $(LDFLAGS)

# C: commands, linked statically with libaether for now
$(BUILD)/C/%: c/%.c c/cmd.h $(BUILD)/libaether.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $< -o $@ $(BUILD)/libaether.a $(LDFLAGS)

$(BUILD)/tests/%: tests/%.c $(BUILD)/libaether.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $< -o $@ $(BUILD)/libaether.a $(GFXLIBS) $(LDFLAGS)

test: $(TESTS) $(PROGS) $(BUILD)/tests/mkvol
	@for t in $(filter-out %/mkvol %/display_demo %/console_test %/menu_test %/gadget_test %/wb_test %/prefs_test %/apps_test %/widget_test,$(TESTS)); do echo "== $$t"; ./$$t || exit 1; done
	@sh tests/run-shell-tests.sh
	@BUILD=$(BUILD) sh tests/run-display-tests.sh

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
