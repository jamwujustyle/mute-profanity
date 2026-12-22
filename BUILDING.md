# Building Mute

The application has no network or paid-service requirement at runtime. Build
dependencies are separate and are not installed by the application.

The app is written in C: `src/core` is shared, `src/linux` holds the Linux
programs and `src/windows` the Windows one. The Python package
`mute_profanity` is no part of the app. It is the reference the C code is
compared with (`make compare`) and the source of the interface texts.

## Windows program

`Mute.exe` is cross-compiled on Linux with MinGW-w64; no Windows machine and
no Python are needed to build it.

```bash
sudo apt install gcc-mingw-w64-x86-64-win32
make windows                    # build/windows/Mute.exe
/usr/bin/python3 tools/package-windows.py    # release/Mute-Windows-x64.zip
```

The one file is the background guard (`Mute.exe engine`), the settings window
(`Mute.exe`, or `Mute.exe settings`) and the command line. It is linked
statically and loads only libraries that every Windows 10 and 11 has.
`tools/package-windows.py` reads the program's headers before it packs: it
refuses a file that is not a 64-bit windowed Windows program, or that needs a
library Windows does not have by itself.

| File | What it is |
| --- | --- |
| `src/windows/controller.c` | what to do with each key: the policy, with no Windows interface in it |
| `src/windows/guard.c` | the keyboard and mouse hooks, and the worker thread beside them |
| `src/windows/overlay.c` | the cooldown screen, one window per monitor |
| `src/windows/settings.c` | the settings window |
| `src/windows/setup.c` | the copy for the user, the start at sign-in, the Start-menu entry, `doctor` |
| `src/windows/main.c` | the command line |

The hook thread never touches the disk and never draws. A worker thread
reads settings and word lists, keeps the counters and owns the cooldown
screen.

### The Windows checks

```bash
make windows-checks    # test-core.exe, test-policy.exe and mute-probe.exe in build/windows
make check-windows WIN_RUN=wine    # the first two, under Wine or on Windows
```

`test-core.exe` and `test-policy.exe` are the core and policy checks built
for Windows. `mute-probe.exe PATH\TO\Mute.exe` drives the real program on a
desktop: it types and clicks into a window of its own while the guard runs,
works the settings window through its controls, and installs and removes
the app for the account it runs under. It sends keys and mouse presses to the
desktop it runs on, so it refuses to start unless `MUTE_PROBE_SANDBOX=1` says
that this is a throwaway session: a CI machine, or a private Wine prefix on a
private display. Do not run it on a desktop you are working on.

The **Tests** workflow builds everything on Ubuntu and runs all three on
`windows-latest` for every pull request.

The **Build downloadable applications** workflow builds the Windows and Linux
downloads. Its Windows part packs the download on Ubuntu, unpacks it on
Windows and runs the three checks against that very file; only then is the
download handed on. It has read-only repository permissions and publishes
nothing by itself.

## Publishing a release

Merging into `master` publishes a release by itself. Describe the change
under `## Unreleased` at the top of `CHANGELOG.md`; nothing else is needed.

When the **Tests** workflow has passed on the merge, the **Publish a release**
workflow runs `tools/prepare-release.py`:

- If only documentation, tests, workflows or the check tools changed since
  the last release (`docs/`, `tests/`, `.github/`, `*.md`, and `tools/`
  except the scripts that build the downloads), it stops: nothing is released.
- Otherwise it picks the version. An Unreleased section with `### Added`,
  `### Changed` or `### Removed` raises the minor number (0.4.0 to 0.5.0);
  anything else raises the patch number (0.4.0 to 0.4.1). Without an
  Unreleased section, the titles of the merged pull requests become the
  release's section.
- It writes the version into `mute_profanity/__init__.py`,
  `src/core/version.h` (`MUTE_VERSION` and `MUTE_VERSION_NUMBERS`) and the
  changelog heading (`## 0.5.0 — 22 December 2026`), commits that to
  `master` as `Release 0.5.0`, and tags it `v0.5.0`. If `master` moved on
  meanwhile, it pushes nothing, and the run for the newer merge releases both.

To choose a version yourself, such as 1.0.0, set it in both files with its
own `## 1.0.0` section in the changelog; the merge releases it as it stands.
Pushing a tag by hand (`git tag v1.0.0 && git push origin v1.0.0`) still
publishes that tag. **Run workflow** on **Publish a release** with a tag builds
that tag again and, with **publish** ticked, publishes it, for instance after
a run that failed; with no tag and **publish** off it shows which version the
branch would release, without pushing anything.

Every path first checks that the tag matches both version statements and that
the changelog has that section, so a mistyped tag publishes nothing. It then
runs the build workflow on the tag and attaches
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

`tools/test-ibus.sh` (`make check-engine`) starts a private D-Bus and a
private `ibus-daemon` with temporary folders, and types into a real IBus input
context: 32 checks.

`build/engine-probe` is the engine's own source built with a question-and-
answer pipe on standard input (`tests/c/engine_probe.c`), so the checks can
read the tracked word and the cooldown. `build/mute-engine`, the program that
is installed, has none of that. The private daemon learns the input methods
from the component file the installer writes, printed by
`build/component-probe`.

To measure the engine at rest in the same private session:

```bash
tools/test-ibus.sh /usr/bin/python3 tools/measure-engine.py build/mute-engine
```

### The window checks

`tools/test-ui.sh` (`make check-settings`) shows the settings window and the
cooldown window inside a temporary virtual X display (`xvfb-run`) with
temporary folders and no session bus: 24 checks.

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

`tools/test-gnome.sh` loads the extension into a private GNOME Shell. When
`build/modal-probe` exists it also drives the cooldown through the programs'
own client.

## Verification

Normal unittest discovery runs portable policy, configuration, dictionary,
installer-script and packaging checks. Every pull request and every push to
`master` runs it on Ubuntu, and the Windows checks on Windows, through
`.github/workflows/tests.yml`. The same workflow builds the C core with GCC
and Clang, runs its checks plain and under the memory detectors, compares it
with the Python implementation, and runs the engine, window and installation
checks on the newest Ubuntu and on Ubuntu 24.04. Locally:

```bash
python3 -m unittest discover -s tests -v
make check check-engine check-settings check-linux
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

The optional Chrome check types real key presses into a Chrome that uses the
engine as its input method, with a fresh profile and a private
Xvfb/D-Bus/IBus session:

```bash
make linux
/usr/bin/python3 tools/test-chrome.py
```

It checks that the address bar still completes and opens an address, and that
in a text field of a page an ordinary word arrives, a swear word starts the
cooldown with its last key withheld, keys are swallowed during the cooldown
and typing continues afterwards. It needs Chrome, XTest and the system Python
`gi`/`websocket` modules, and it never uses the normal browser profile or
desktop input.

The display/session runners create private temporary environments; they must not
be pointed at a normal desktop bus. Windows native-hook smoke tests must likewise
run only in a disposable Windows session or the isolated Wine build environment.
Test results and generated artifacts must be described as prepared, built,
verified or published according to what was actually observed.

References: [PyInstaller usage](https://pyinstaller.org/en/stable/usage.html),
[PyInstaller platform-specific builds](https://pyinstaller.org/en/stable/operating-mode.html),
[Python Windows releases](https://www.python.org/downloads/windows/).
