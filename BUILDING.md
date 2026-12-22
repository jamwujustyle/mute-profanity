# Building Mute

The application has no network or paid-service requirement at runtime. Build
dependencies are separate and are not installed by the application.

The Linux app is written in C (`src/core`, `src/linux`). The Windows app is
still the Python package `mute_profanity`, which is also the reference the C
core is compared with.

## Windows executable

Use Windows x64 with Python 3.14 and Tk. Install the pinned build tool:

```powershell
python -m pip install PyInstaller==6.22.3
python tools/build-windows.py
```

The builder creates a windowed, one-file executable and portable ZIP under
`release/`. It excludes Linux-only GI/IBus modules. The packaged executable
contains Python and Tk; its users do not need to install Python.

The manual **Build downloadable applications** GitHub Actions workflow can build
Windows and Linux artifacts. It has read-only repository permissions and does
not publish a release. Running that workflow or publishing its outputs is a
separate repository action; creating the workflow does not run or publish it.

The optional Wine helper builds in an isolated temporary prefix/display. It
uses official Python and verifies the release checksum before executing the
installer. Wine smoke tests can catch import/ABI/startup issues, but native
Windows behavior still needs verification on real Windows hardware.

## Publishing a release

Pushing a version tag publishes a release:

1. Set the same version in `mute_profanity/__init__.py` (`__version__`) and
   in `src/core/version.h` (`MUTE_VERSION`).
2. Describe the version under a `## <version>` heading in `CHANGELOG.md`.
3. Merge, then run the **Build downloadable applications** workflow once by
   hand to see every download build and pass.
4. Tag that commit and push the tag: `git tag v0.4.0 && git push origin v0.4.0`.

The **Publish a release** workflow first checks that the tag matches both
version statements and that the changelog has that section, so a mistyped tag
publishes nothing. It then runs the build workflow and attaches
`Mute-Linux-x86_64.tar.gz`, `Mute-Linux-aarch64.tar.gz`,
`Mute-Windows-x64.zip`, `install.sh` and `SHA256SUMS` to a GitHub release whose
notes are the install instructions and the changelog section
(`tools/release-notes.py v0.4.0` prints them).

The build workflow's Linux job runs once for each processor, on Ubuntu 24.04:
the oldest release the downloads are meant for, so that they also run on
newer ones. It builds and checks the programs, packs them, rehearses
`install.sh` against the fresh download in an empty home folder with no
session bus, and then runs the installation checks on the unpacked download
itself, before anything is uploaded.

`install.sh` is the script behind the one-line install. It picks the download
for the processor, downloads it and `SHA256SUMS` from a release, refuses a
download that does not match its checksum, starts both programs once to see
that this system can run them, and runs `bin/profanity install` from the
unpacked copy. It accepts only HTTPS from GitHub unless `MUTE_DOWNLOAD_BASE`
names another source, which is how the tests and the workflow point it at a
local server. The download is unpacked in the user's cache folder, because a
temporary folder may forbid running programs.

## Linux download

```bash
make stage
python3 tools/package-linux.py
```

This creates `release/Mute-Linux-<processor>.tar.gz` from `build/stage`: the
three programs, the icon, the GNOME extension, the README and the licence, and
nothing else that the folder may hold. The processor is read from the programs
themselves. The same programs always give the same file, byte for byte.

A build made on your own machine runs there and on newer systems. The
published downloads are built on Ubuntu 24.04 for that reason. The programs
use the system's GTK 3, GLib and IBus libraries and carry no runtime of their
own.

Supported automatic setup currently targets Ubuntu GNOME, versions 46 to 50.
GNOME's whole-desktop cooldown companion requires one new login after initial
staging.
No administrator rights are required for the per-user application installation.

## The C core

The Linux app is C so that it stays small in memory:

- `src/core`: the detection rules, the typing logic, settings, counters, word
  lists and interface texts as a library with no dependencies beyond a C11
  compiler and libc.
- `src/linux`: three programs on top of it. `mute-engine` is the IBus input
  method, `profanity` is the command (including `install` and `uninstall`),
  and `mute-settings` is the settings window and the fallback cooldown window.
  They need the IBus, GLib and GTK 3 development files (`libibus-1.0-dev`,
  `libglib2.0-dev`, `libgtk-3-dev`).

```bash
make                  # build/libmutecore.a and the check programs
make check            # the C checks (tests/c/test_core.c)
make check-sanitize   # the same, plus damaged input for every reader,
                      # under AddressSanitizer and UBSan
make compare          # every answer against the Python implementation

make linux            # the three programs and the probes the checks use
make stage            # build/stage: the app as a folder that installs itself
make check-engine     # the engine inside a private IBus session
make check-settings   # the windows inside a private virtual display
make check-linux      # install, switch on, type, remove: in private folders
```

Each of the last three has a `-sanitize` twin that repeats it under
AddressSanitizer and UBSan.

`build/stage` holds `bin/` (the three programs, stripped), `assets/` (the
icon and the GNOME extension), the README and the licence. Running
`bin/profanity install` from such a folder copies it to
`~/.local/share/mute-profanity` and writes the IBus component, the systemd
drop-in, the menu entry, the extension and the `profanity` command. It
switches nothing on.

The interface texts live in `mute_profanity/i18n.py`. After changing one, run
`python3 tools/gen-texts.py` to rewrite `src/core/texts_data.h`; the workflow
fails if the two disagree.

The C core must behave exactly like the Python modules it was ported from.
`make compare` (`tools/differential.py`) asks both the same questions and
fails on any difference: the rule patterns, the Unicode properties and
normalization of every code point, word lists and generated disguises under
several configurations, settings files, word-list folders, the counters and
cooldown lengths. Pass your own lists with
`python3 tools/differential.py --words FILE[:ENCODING]`, and add `--prefixes`
to check every typed beginning of every word.

While both implementations exist, change a rule or an exception in both:
`mute_profanity/detector.py` and `src/core/detector.c`,
`mute_profanity/innocent.py` and `src/core/innocent.h`. The comparison fails
until they agree.

Text is handled with tables generated from Python's own Unicode database, so
the comparison needs a Python with the same Unicode version (16.0, Python
3.14). `tools/gen-unicode.py` rewrites `src/core/unicode_data.h`; run it only
to move to a newer Unicode version.

The checks write only inside temporary folders of their own and stop if the
settings folder would resolve anywhere else.

### The engine checks

`tools/test-ibus.sh` starts a private D-Bus and a private `ibus-daemon` with
temporary folders, and types into a real IBus input context. The same 32
checks run against both engines:

```bash
tools/test-ibus.sh                                        # the Python engine
MUTE_ENGINE_PROBE=build/engine-probe tools/test-ibus.sh   # the C engine
```

`build/engine-probe` is the engine's own source built with a question-and-
answer pipe on standard input (`tests/c/engine_probe.c`), so the checks can
read the tracked word and the cooldown. `build/mute-engine`, the program that
will be installed, has none of that.

To measure an engine at rest in the same private session:

```bash
tools/test-ibus.sh /usr/bin/python3 tools/measure-engine.py build/mute-engine
tools/test-ibus.sh /usr/bin/python3 tools/measure-engine.py /usr/bin/python3 run.py engine --ibus
```

### The window checks

`tools/test-ui.sh` shows the settings window and the cooldown window inside a
temporary virtual X display (`xvfb-run`) with temporary folders and no session
bus:

```bash
tools/test-ui.sh                                           # the Python window
MUTE_SETTINGS_PROBE=build/settings-probe tools/test-ui.sh  # the C window
```

`build/settings-probe` is the settings program's own source built with a
command pipe on standard input (`tests/c/settings_probe.c`). The checks press
its buttons and read its labels. The probe answers what the window would ask
of the desktop, so the input sources are never read, and "Start the filter"
runs an inert command there.

### The installation checks

`tools/test-linux.sh` runs the staged programs the way a user would, with
everything they touch placed under one temporary folder:

- every check gets a home folder of its own, once with an ordinary name and
  once with spaces, quotes, `%`, `$` and a backtick in it;
- GNOME's input sources are a settings file in that folder
  (`GSETTINGS_BACKEND=keyfile`);
- `systemctl` is a stand-in that starts a private `ibus-daemon` with the
  component path taken from the installed drop-in, which is what the real
  service does after `profanity on` restarts it;
- words are then typed through a real IBus input context into the engine that
  the private daemon started from the installed folder.

The script unsets the display, the session bus and the IBus address before it
starts, and the checks refuse to run outside its folder. Do not run
`build/stage/bin/profanity install`, `on`, `off` or `uninstall` by hand unless
you mean to change your own desktop.

`MUTE_MODAL_PROBE=build/modal-probe tools/test-gnome.sh` adds the C client of
the whole-desktop cooldown to the private GNOME Shell check.

## Verification

Normal unittest discovery runs portable policy, configuration, dictionary,
installer and packaging checks. Every pull request and every push to `master`
runs it on Ubuntu, and the Windows checks on Windows, through
`.github/workflows/tests.yml`. The same workflow builds the C core with GCC
and Clang, runs its checks plain and under the memory detectors, and compares
it with the Python implementation. Platform integration checks opt in
separately:

```bash
python3 -m unittest discover -s tests -v
bash tools/test-ibus.sh
bash tools/test-ui.sh
bash tools/test-gnome.sh
```

`tools/test-gnome.sh` starts a private Shell: nested on Xvfb through GNOME 48,
headless with one virtual monitor from GNOME 49, where the nested backend no
longer exists.

After changing a detection rule, audit it against ordinary vocabulary. The
audit checks every word twice, finished and letter by letter, and prints what
the rules would block. Real profanity in the list is expected output; an
ordinary word belongs in `mute_profanity/innocent.py` with a regression test.

```bash
python3 tools/audit.py /usr/share/dict/words
python3 tools/audit.py --numbers 1000000
python3 tools/audit.py --encoding cp1251 russian-forms.txt
```

The optional native Chrome autocomplete regression uses a fresh profile and
private Xvfb/D-Bus/IBus session:

```bash
/usr/bin/python3 tools/test-chrome.py
```

It needs Chrome, XTest and the system Python `gi`/`websocket` modules, and it
never uses the normal browser profile or desktop input.

The display/session runners create private temporary environments; they must not
be pointed at a normal desktop bus. Windows native-hook smoke tests must likewise
run only in a disposable Windows session or the isolated Wine build environment.
Test results and generated artifacts must be described as prepared, built,
verified or published according to what was actually observed.

References: [PyInstaller usage](https://pyinstaller.org/en/stable/usage.html),
[PyInstaller platform-specific builds](https://pyinstaller.org/en/stable/operating-mode.html),
[Python Windows releases](https://www.python.org/downloads/windows/).
