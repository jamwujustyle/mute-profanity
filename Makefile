# Mute: the C build. `make` builds everything this machine can; `make check`
# runs the C checks.
CC ?= cc
CSTD = -std=c11
WARNINGS = -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wvla
CFLAGS ?= -O2 -g
BUILD ?= build
PYTHON ?= python3

CORE_SOURCES = $(wildcard src/core/*.c)
CORE_OBJECTS = $(patsubst src/core/%.c,$(BUILD)/core/%.o,$(CORE_SOURCES))
CORE_HEADERS = $(wildcard src/core/*.h)

SANITIZE = -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer

.PHONY: all check check-sanitize compare fuzz clean
all: $(BUILD)/mute-ref $(BUILD)/test-core $(BUILD)/fuzz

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
