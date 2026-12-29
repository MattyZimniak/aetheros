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

BUILD   := build
LIBSRC  := $(wildcard lib/*.c)
LIBOBJ  := $(LIBSRC:%.c=$(BUILD)/%.o)
TESTS   := $(patsubst tests/%.c,$(BUILD)/tests/%,$(wildcard tests/*.c))

all: $(BUILD)/libaether.a $(BUILD)/libaether.so

$(BUILD)/%.o: %.c $(wildcard include/aether/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/libaether.a: $(LIBOBJ)
	ar rcs $@ $^

$(BUILD)/libaether.so: $(LIBOBJ)
	$(CC) -shared -Wl,-soname,libaether.so.0 -o $@ $^ $(LDFLAGS)

$(BUILD)/tests/%: tests/%.c $(BUILD)/libaether.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $< -o $@ $(BUILD)/libaether.a $(LDFLAGS)

test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
