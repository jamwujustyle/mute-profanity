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

GTK_CFLAGS ?= $(patsubst -I%,-isystem %,$(shell $(PKG_CONFIG) --cflags gtk+-3.0 ibus-1.0 2>/dev/null))
GTK_LIBS ?= $(shell $(PKG_CONFIG) --libs gtk+-3.0 ibus-1.0 2>/dev/null)

CORE_SOURCES = $(wildcard src/core/*.c)
CORE_OBJECTS = $(patsubst src/core/%.c,$(BUILD)/core/%.o,$(CORE_SOURCES))
CORE_HEADERS = $(wildcard src/core/*.h)
LINUX_HEADERS = $(wildcard src/linux/*.h)
ENGINE_OBJECTS = $(BUILD)/linux/compose.o $(BUILD)/linux/modal.o
CLI_OBJECTS = $(BUILD)/linux/desktop.o $(BUILD)/linux/install.o $(BUILD)/linux/modal.o

# What the Windows guard does with each key: plain C, checked on every system.
POLICY = src/windows/controller.c

SANITIZE = -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer

# Windows is cross-compiled with MinGW-w64: one program that needs nothing
# but Windows itself.
WIN_CC ?= x86_64-w64-mingw32-gcc-win32
WIN_BUILD ?= $(BUILD)/windows
WIN_CFLAGS ?= -O2
WIN_FLAGS = $(CSTD) $(WARNINGS) $(WIN_CFLAGS) -D__USE_MINGW_ANSI_STDIO=1 -DUNICODE -D_UNICODE
WIN_CORE_OBJECTS = $(patsubst src/core/%.c,$(WIN_BUILD)/core/%.o,$(CORE_SOURCES))
WIN_WINDRES ?= x86_64-w64-mingw32-windres
WIN_STRIP ?= x86_64-w64-mingw32-strip
WIN_SOURCES = $(wildcard src/windows/*.c)
WIN_HEADERS = $(wildcard src/windows/*.h)
WIN_LIBS = -lcomctl32 -lshell32 -lole32 -luuid -ladvapi32 -lgdi32 -luser32 -lkernel32
# How to start a Windows program here: empty on Windows, a Wine command elsewhere.
WIN_RUN ?=

.PHONY: all linux stage check check-sanitize check-engine check-engine-sanitize check-linux \
	check-linux-sanitize check-settings check-settings-sanitize compare fuzz clean \
	windows windows-checks check-windows
all: $(BUILD)/mute-ref $(BUILD)/test-core $(BUILD)/test-policy $(BUILD)/fuzz

# The Linux programs, and the probes their checks drive them through.
linux: $(BUILD)/mute-engine $(BUILD)/engine-probe $(BUILD)/profanity $(BUILD)/mute-settings \
	$(BUILD)/settings-probe $(BUILD)/modal-probe $(BUILD)/component-probe

# The C engine inside a private IBus session: private buses and temporary
# folders only, never the desktop's own input method.
# The app as it is delivered: this folder installs itself with bin/profanity install.
STAGE ?= $(BUILD)/stage
STRIP ?= strip
PROGRAMS = profanity mute-engine mute-settings

stage: $(addprefix $(BUILD)/,$(PROGRAMS))
	rm -rf -- "$(STAGE)/bin" "$(STAGE)/assets"
	mkdir -p "$(STAGE)/bin" "$(STAGE)/assets/gnome-extension"
	cp $(addprefix $(BUILD)/,$(PROGRAMS)) "$(STAGE)/bin/"
	$(STRIP) $(addprefix "$(STAGE)/bin/",$(PROGRAMS))
	cp assets/mute-profanity.svg "$(STAGE)/assets/"
	cp assets/gnome-extension/metadata.json assets/gnome-extension/extension.js "$(STAGE)/assets/gnome-extension/"
	cp README.md LICENSE "$(STAGE)/"

# Install, switch on, type through and remove the staged app in private folders.
check-linux: stage
	MUTE_STAGE="$(STAGE)" tools/test-linux.sh

check-linux-sanitize:
	$(MAKE) BUILD=$(BUILD)/sanitize CFLAGS="$(SANITIZE)" STRIP=true check-linux

# The settings and cooldown windows, in a private virtual display.
check-settings: $(BUILD)/settings-probe
	MUTE_SETTINGS_PROBE=$(BUILD)/settings-probe tools/test-ui.sh

# GTK and its libraries keep memory until the process ends: only the errors count here.
check-settings-sanitize:
	ASAN_OPTIONS=detect_leaks=0 $(MAKE) BUILD=$(BUILD)/sanitize CFLAGS="$(SANITIZE)" check-settings

check-engine: $(BUILD)/engine-probe $(BUILD)/component-probe
	MUTE_ENGINE_PROBE=$(BUILD)/engine-probe tools/test-ibus.sh

check-engine-sanitize:
	$(MAKE) BUILD=$(BUILD)/sanitize CFLAGS="$(SANITIZE)" check-engine

# The C checks; they write only inside a temporary folder of their own.
check: $(BUILD)/test-core $(BUILD)/test-policy
	$(BUILD)/test-core
	$(BUILD)/test-policy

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

$(BUILD)/profanity: src/linux/cli.c $(CLI_OBJECTS) $(BUILD)/libmutecore.a $(CORE_HEADERS) $(LINUX_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $(IBUS_CFLAGS) $< $(CLI_OBJECTS) $(BUILD)/libmutecore.a \
		$(IBUS_LIBS) -lm $(LDFLAGS) -o $@

$(BUILD)/mute-settings: src/linux/settings.c $(CLI_OBJECTS) $(BUILD)/libmutecore.a $(CORE_HEADERS) $(LINUX_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $(GTK_CFLAGS) $< $(CLI_OBJECTS) $(BUILD)/libmutecore.a \
		$(GTK_LIBS) -lm $(LDFLAGS) -o $@

$(BUILD)/settings-probe: tests/c/settings_probe.c src/linux/settings.c $(CLI_OBJECTS) $(BUILD)/libmutecore.a \
		$(CORE_HEADERS) $(LINUX_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $(GTK_CFLAGS) $< $(CLI_OBJECTS) $(BUILD)/libmutecore.a \
		$(GTK_LIBS) -lm $(LDFLAGS) -o $@

$(BUILD)/modal-probe: tests/c/modal_probe.c $(BUILD)/linux/modal.o $(LINUX_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $(IBUS_CFLAGS) $< $(BUILD)/linux/modal.o $(IBUS_LIBS) -lm $(LDFLAGS) -o $@

$(BUILD)/component-probe: tests/c/component_probe.c $(CLI_OBJECTS) $(BUILD)/libmutecore.a $(LINUX_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $(IBUS_CFLAGS) $< $(CLI_OBJECTS) $(BUILD)/libmutecore.a \
		$(IBUS_LIBS) -lm $(LDFLAGS) -o $@

$(BUILD)/engine-probe: tests/c/engine_probe.c src/linux/engine.c $(ENGINE_OBJECTS) $(BUILD)/libmutecore.a \
		$(CORE_HEADERS) $(LINUX_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $(IBUS_CFLAGS) $< $(ENGINE_OBJECTS) $(BUILD)/libmutecore.a \
		$(IBUS_LIBS) -lm -ldl $(LDFLAGS) -o $@

$(BUILD)/libmutecore.a: $(CORE_OBJECTS)
	$(AR) rcs $@ $^

$(BUILD)/mute-ref: tests/c/ref.c $(POLICY) src/windows/controller.h $(BUILD)/libmutecore.a $(CORE_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $< $(POLICY) $(BUILD)/libmutecore.a -o $@

$(BUILD)/test-core: tests/c/test_core.c $(BUILD)/libmutecore.a $(CORE_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $< $(BUILD)/libmutecore.a -lm -o $@

$(BUILD)/test-policy: tests/c/test_policy.c $(POLICY) src/windows/controller.h $(BUILD)/libmutecore.a $(CORE_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $< $(POLICY) $(BUILD)/libmutecore.a -lm -o $@

$(BUILD)/fuzz: tests/c/fuzz.c $(BUILD)/libmutecore.a $(CORE_HEADERS)
	$(CC) $(CSTD) $(WARNINGS) $(CFLAGS) $< $(BUILD)/libmutecore.a -lm -o $@

# ---- Windows ----

# The core and policy checks as Windows programs. They are built here and run
# on Windows (or under Wine with WIN_RUN): `make check-windows WIN_RUN=wine`.
windows-checks: $(WIN_BUILD)/test-core.exe $(WIN_BUILD)/test-policy.exe $(WIN_BUILD)/mute-probe.exe

check-windows: windows-checks
	$(WIN_RUN) $(WIN_BUILD)/test-core.exe
	$(WIN_RUN) $(WIN_BUILD)/test-policy.exe

# Mute.exe: the guard, the settings window and the terminal command in one file.
windows: $(WIN_BUILD)/Mute.exe

$(WIN_BUILD)/resources.o: src/windows/mute.rc src/windows/mute.manifest assets/mute.ico src/core/version.h
	@mkdir -p $(dir $@)
	$(WIN_WINDRES) --preprocessor=$(WIN_CC) --preprocessor-arg=-E --preprocessor-arg=-xc \
		--preprocessor-arg=-DRC_INVOKED -I src/windows -O coff $< -o $@

$(WIN_BUILD)/Mute.exe: $(WIN_SOURCES) $(WIN_HEADERS) $(WIN_CORE_OBJECTS) $(WIN_BUILD)/resources.o $(CORE_HEADERS)
	$(WIN_CC) $(WIN_FLAGS) -municode -mwindows $(WIN_SOURCES) $(WIN_CORE_OBJECTS) $(WIN_BUILD)/resources.o \
		-static $(WIN_LIBS) -lm -o $@
	$(WIN_STRIP) $@

$(WIN_BUILD)/core/%.o: src/core/%.c $(CORE_HEADERS)
	@mkdir -p $(dir $@)
	$(WIN_CC) $(WIN_FLAGS) -c $< -o $@

$(WIN_BUILD)/test-core.exe: tests/c/test_core.c $(WIN_CORE_OBJECTS) $(CORE_HEADERS)
	$(WIN_CC) $(WIN_FLAGS) $< $(WIN_CORE_OBJECTS) -static -lm -o $@

$(WIN_BUILD)/test-policy.exe: tests/c/test_policy.c $(POLICY) src/windows/controller.h $(WIN_CORE_OBJECTS) $(CORE_HEADERS)
	$(WIN_CC) $(WIN_FLAGS) $< $(POLICY) $(WIN_CORE_OBJECTS) -static -lm -o $@

# Types and clicks at the real Mute.exe on a Windows desktop; see the file.
$(WIN_BUILD)/mute-probe.exe: tests/c/windows_probe.c $(WIN_HEADERS) $(WIN_CORE_OBJECTS) $(CORE_HEADERS)
	$(WIN_CC) $(WIN_FLAGS) -municode -mconsole $< $(WIN_CORE_OBJECTS) -static -lcomctl32 -ladvapi32 -lgdi32 -luser32 \
		-lm -o $@

clean:
	rm -rf $(BUILD)
