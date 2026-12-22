# Mute: the C build. `make` builds everything this machine can; `make check`
# runs the C checks.
CC ?= cc
CSTD = -std=c11
WARNINGS = -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wvla
CFLAGS ?= -O2 -g
BUILD ?= build
PYTHON ?= python3

# The Linux input method needs the IBus and GLib development files.
PKG_CONFIG ?= pkg-config
IBUS_CFLAGS ?= $(patsubst -I%,-isystem %,$(shell $(PKG_CONFIG) --cflags ibus-1.0 gio-2.0 2>/dev/null))
IBUS_LIBS ?= $(shell $(PKG_CONFIG) --libs ibus-1.0 gio-2.0 2>/dev/null)

CORE_SOURCES = $(wildcard src/core/*.c)
CORE_OBJECTS = $(patsubst src/core/%.c,$(BUILD)/core/%.o,$(CORE_SOURCES))
CORE_HEADERS = $(wildcard src/core/*.h)
LINUX_HEADERS = $(wildcard src/linux/*.h)
ENGINE_OBJECTS = $(BUILD)/linux/compose.o $(BUILD)/linux/modal.o

SANITIZE = -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer

.PHONY: all linux check check-sanitize check-engine check-engine-sanitize compare fuzz clean
all: $(BUILD)/mute-ref $(BUILD)/test-core $(BUILD)/fuzz

# The Linux programs: the input-method engine, and the same engine with a
# window into its state for tools/test-ibus.sh.
linux: $(BUILD)/mute-engine $(BUILD)/engine-probe

# The C engine inside a private IBus session: private buses and temporary
# folders only, never the desktop's own input method.
check-engine: $(BUILD)/engine-probe
	MUTE_ENGINE_PROBE=$(BUILD)/engine-probe tools/test-ibus.sh

check-engine-sanitize:
	$(MAKE) BUILD=$(BUILD)/sanitize CFLAGS="$(SANITIZE)" check-engine

# The C checks; they write only inside a temporary folder of their own.
check: $(BUILD)/test-core
	$(BUILD)/test-core

# The same checks, and damaged input for every reader, with the memory and
# undefined-behaviour detectors.
check-sanitize:
	$(MAKE) BUILD=$(BUILD)/sanitize CFLAGS="$(SANITIZE)" check fuzz

fuzz: $(BUILD)/fuzz
	$(BUILD)/fuzz $(FUZZ_ROUNDS)

# Every answer of the C core against the Python reference. It needs a Python
# with the Unicode version of src/core/unicode_data.h (Python 3.14 today).
compare: $(BUILD)/mute-ref
	$(PYTHON) tools/differential.py --helper $(BUILD)/mute-ref

$(BUILD)/core/%.o: src/core/%.c $(CORE_HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) -c $< -o $@

$(BUILD)/linux/%.o: src/linux/%.c $(CORE_HEADERS) $(LINUX_HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $(IBUS_CFLAGS) -c $< -o $@

$(BUILD)/mute-engine: src/linux/engine.c $(ENGINE_OBJECTS) $(BUILD)/libmutecore.a $(CORE_HEADERS) $(LINUX_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $(IBUS_CFLAGS) $< $(ENGINE_OBJECTS) $(BUILD)/libmutecore.a \
		$(IBUS_LIBS) -lm -ldl $(LDFLAGS) -o $@

$(BUILD)/engine-probe: tests/c/engine_probe.c src/linux/engine.c $(ENGINE_OBJECTS) $(BUILD)/libmutecore.a \
		$(CORE_HEADERS) $(LINUX_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $(IBUS_CFLAGS) $< $(ENGINE_OBJECTS) $(BUILD)/libmutecore.a \
		$(IBUS_LIBS) -lm -ldl $(LDFLAGS) -o $@

$(BUILD)/libmutecore.a: $(CORE_OBJECTS)
	$(AR) rcs $@ $^

$(BUILD)/mute-ref: tests/c/ref.c $(BUILD)/libmutecore.a $(CORE_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $< $(BUILD)/libmutecore.a -o $@

$(BUILD)/test-core: tests/c/test_core.c $(BUILD)/libmutecore.a $(CORE_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $< $(BUILD)/libmutecore.a -lm -o $@

$(BUILD)/fuzz: tests/c/fuzz.c $(BUILD)/libmutecore.a $(CORE_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $< $(BUILD)/libmutecore.a -lm -o $@

clean:
	rm -rf $(BUILD)
