# Verification

## 24 December 2026 — Linux: the cooldown page without animations (unreleased)

The page that covers the screen made the whole desktop stutter. Both places it
appears were changed: the GNOME extension and the fallback window of
`mute-settings`. Observed on Ubuntu 26.04.1 (x86-64, GNOME Shell 50.1, GTK
3.24). Nothing was installed or switched on in the desktop session.

### Measured

A private headless GNOME Shell on the laptop's own integrated graphics, one
virtual monitor of 2560x1600 at 240 Hz and 133 % scaling, three cooldowns of
five to six seconds with each version. A timer in the Shell's main loop
recorded how long the loop was held up; one frame at 240 Hz lasts 4.2 ms.

| | 0.6.0 | now |
| --- | --- | --- |
| Main loop held up for longer than a frame | 90 to 94 % of the time | 3 to 4 % |
| Longest single hold-up | 507 to 617 ms, in both runs that recorded the moment also in the middle of the cooldown | 72 to 74 ms, when the page opens |
| Painting the background, each time (median) | 188 to 209 ms | 0.9 to 1.0 ms |
| Painting the ring, each time (median) | 15 to 25 ms | 2.3 to 2.5 ms |
| How often the ring was painted | 144 to 275 times | 10 or 11 times |

Opening the page still takes about 0.13 seconds in two parts. In the two runs
that recorded when each hold-up came, none after that was longer than 14 ms.

### Checks

- `make check`: 565 and 116 core checks, none failed; again under
  AddressSanitizer and UBSan with the damaged-input run, none failed.
- `make check-engine` (32), `make check-settings` (28) and `make check-linux`
  (46): passed; again under AddressSanitizer and UBSan, passed. New: the
  fallback window is drawn for its seconds, not for frames.
- `tools/test-gnome.sh` in a private headless GNOME Shell 50.1: passed.
- `python3 -m unittest discover -s tests`: 239 run, passed; 107 need a display
  or a private session and are covered by the runners above. New: the
  extension starts no animation, has one timer of 250 ms, and asks for the
  ring only when the number changes.

### Looked at

- The extension's page in the headless Shell above and the fallback window at
  1280x1024: the background and the glow show no blocks or edges from being
  stretched.
- The README's demo, recorded again with these programs the way the previous
  one was: the engine typing into Chrome in a private X display, with sample
  counters.

### Not checked

- The signed-in desktop session, and several monitors at once.
- GNOME Shell 46 to 49.

## 22 December 2026 — Windows: the app in C, and its download (unreleased)

`Mute.exe` is now a C program: the background filter, the settings window and
the command line in one file. The download holds it in place of the Python
build, the Python Windows app is removed, and Ctrl+Shift+F12 no longer pauses
the filter on Windows. Built and checked on Ubuntu 26.04.1 (x86-64) with
MinGW-w64, under Wine 10.0 in a private prefix on a private virtual display,
and on GitHub's `windows-latest` machine. Nothing was installed or switched on
in the desktop session, and no Windows PC was used.

### On Windows itself (GitHub Actions, `windows-latest`)

- The build workflow, run by hand on the branch: `Mute.exe` (352,256 bytes)
  was cross-compiled and packed on Ubuntu 24.04 into `Mute-Windows-x64.zip`
  (206,768 bytes), the download was unpacked on Windows, and against that
  file the probe passed **193 checks, none failed**. Both Linux downloads
  built and passed in the same run.
- What the probe does there with the real program and real hooks: ordinary
  words and numbers pass; a swear word loses its last key and its typed
  letters; keys and mouse presses are withheld during the cooldown; a word
  that could still become an ordinary one is judged when it ends, at a
  boundary key or a mouse press; a password field is left alone; with erasing
  off the word is blocked and stays; Ctrl+Shift+F12 changes nothing, during a
  cooldown or outside one; `pause` ends a running cooldown and `resume` ends
  the pause; Russian is typed on a Russian keyboard layout; keys sent by a
  program are not judged in ordinary use. In the settings window: every
  control exists and lies inside the window, a change of display scaling
  rebuilds it and keeps what was typed, saving and its refusals, the word
  check, pause and resume, Start (which installs for the account and sets the
  start at sign-in), Mute's own window being exempt, Stop, a second copy, the
  Russian interface, and install, on, off and uninstall from the command line.
- Measured in that run: the filter held 2,020 KB of its own memory (7,700 KB
  counting shared system libraries) and used 0.0 ms of processor time in three
  idle seconds; the settings window held 2,620 KB of its own.
- `test-core.exe`: 562 checks, and `test-policy.exe`: 116 checks, none failed.
- The first run on Windows, of an earlier state, failed 2 of 181 checks, both
  in the scaling test. One was the probe: Windows copies the rectangle of a
  scaling message from the sending program. The other was real: at 150 % the
  settings window asked for more height than a 1920x1080 screen has. It now
  lays itself out smaller on such a screen; on the runner's 1024x720 of free
  screen it took 548x653.

### Locally

- `make check`: 565 core checks and 116 policy checks, none failed; again
  under AddressSanitizer and UBSan with 20,000 rounds of damaged input.
- `make compare`: every comparison agrees, among them 1,294,218 steps of
  random key and mouse sequences through the key policy in C and in Python.
- `python3 -m unittest discover -s tests`: 238 run, all passed; 107 need a
  display or a private session and are covered by the Linux runners.
- The probe under Wine, on a 1280x1024, a 1600x1200 and a 1024x768 screen:
  188, 187 and 188 checks, none failed (where the screen has room for the
  window at 150 %, the scaling test has one check fewer). Wine has no Russian
  layout and does not report a program's own memory, so those parts are
  skipped there.
- `tools/package-windows.py` on the real program and on a console program, a
  Linux program and synthetic programs for other processors or with foreign
  libraries: packed the first, refused the others.

### Looked at

- The settings window, all four tabs in English and two in Russian, the same
  on an 800x600 screen where it has to shrink, and the cooldown screen, as
  pictures from the private Wine display.

### Not checked

- A physical Windows PC. The probe sends its keys and the filter is told to
  treat them as typed, so the path from a real keyboard is not exercised.
- Real applications (browsers, chat programs, editors), applications running
  as administrator, several monitors, a monitor that really changes its
  scaling, Windows 10 (the runner is Windows Server), and an update over an
  installed Python build. The update uses the same folder, start entry and
  shortcut names, which was read in the code and not run.
- How the text looks with Windows' own fonts: the pictures are from Wine.

## 22 December 2026 — releases publish themselves on every merge (unreleased)

The **Publish a release** workflow now also runs after the **Tests** workflow
passes on `master`, prepares the version with `tools/prepare-release.py`,
commits and tags it, and builds and publishes the tag. Nothing was published
while checking it.

### Checks

- `tests/test_prepare_release.py`: 12 tests, passed. They cover which changed
  files make a release, minor and patch bumps from the changelog headings, the
  Unreleased section becoming the version, merged pull request titles when
  the changelog says nothing, the newest tag winning over an older base, a
  version set by hand, and the workflow following **Tests** by its name. The
  repository tests run in throwaway git repositories.
- `python3 -m unittest discover -s tests`: 305 run, all passed; 107 need a
  display or a private session.
- The script on a clone of the real history: it picks 0.5.0, moves
  `__version__`, `MUTE_VERSION` and `MUTE_VERSION_NUMBERS`, and renames
  `## Unreleased`; `tools/release-notes.py v0.5.0` and
  `tests/test_release_notes.py` pass on the result.
- actionlint 1.7.12 on `release.yml`, `build.yml` and `tests.yml`: no findings.

### On GitHub Actions, from the branch, publishing nothing

- Run by hand with no tag and **publish** off: the prepare job found changes
  since v0.4.0, committed `Release 0.5.0` locally (three files, four lines)
  and reported "v0.5.0 would be released; nothing was pushed".
- Run by hand with tag `v0.4.0` and **publish** off: the prepare, notes and
  all three build jobs checked out `refs/tags/v0.4.0`; both Linux builds,
  their installation checks ("Mute 0.4.0") and the Windows build passed; the
  publish job was skipped.

### Not checked before merging

- The run started by a real merge (`workflow_run` after **Tests**), its push
  to `master` and the publishing: the first one is this change's own merge.
- Two merges landing while a release runs; the atomic push and the queued
  run are meant to release both, but this was not provoked.

## 22 December 2026 — Linux: the settings window's new look (unreleased)

The settings window gains the app's mark with the heading and the version, a
status line coloured by the state of the filter, and headings over the groups
of switches. No setting, text key or saved file changed. Observed on Ubuntu
26.04.1 (x86-64, GTK 3.24). Nothing was installed or switched on in the
desktop session.

### Checks

- `make check`: 567 core checks, none failed.
- `make check-settings`: 28 window checks in a private display, passed; again
  under AddressSanitizer and UBSan, passed. New: the status line is neutral
  before the filter is set up, green when its source is active, amber while
  paused, and neutral again when the filter is switched off.
- `make check-engine`: 32 checks in a private IBus session, passed. This run
  is on the merged cooldown page as well.
- `tools/test-linux.sh`: 46 installation checks, passed.
- `python3 -m unittest discover -s tests`: 294 run, all passed; 107 need a
  display or a private session and are covered by the runners above.

### Looked at

- The window in a private X display, light with English texts and dark with
  Russian texts, and at twice the scale for the pictures in the README, which
  are retaken.

### Not checked

- A real desktop session, a high-contrast theme, and themes other than the
  one of the test display.
- `tools/test-gnome.sh` was not run again: the extension is unchanged.

## 22 December 2026 — Linux: the new cooldown page (unreleased)

The cooldown page is redrawn in both places it appears: the fallback window of
`mute-settings` and the GNOME extension. The input method sends the strike and
the counters with the cooldown. Observed on Ubuntu 26.04.1 (x86-64, GNOME
Shell 50.1, GTK 3.24). Nothing was installed or switched on in the desktop
session.

### Checks

- `make check`: 567 core checks, none failed.
- `make check-engine`: 32 checks in a private IBus session, passed; again
  under AddressSanitizer and UBSan, passed.
- `make check-settings`: 27 window checks in a private display, passed; again
  under AddressSanitizer and UBSan, passed. New: the counters and the strike
  label, a different line for every reaction, no label and no counters on a
  first strike with counting off, and a page that still counts down and closes
  with animations switched off.
- `tools/test-linux.sh`: 46 installation checks, passed; `mute-settings`
  refuses a `--strike` that is not a whole number from 1.
- `tools/test-gnome.sh` in a private headless GNOME Shell 50.1, passed: Show,
  Present with the counters, Present with details that are not numbers,
  expiry, Hide, and the programs' own client. The Shell log is checked for
  page errors and for actors used after disposal.
- `python3 -m unittest discover -s tests`: 293 run, all passed; 106 need a
  display or a private session and are covered by the runners above. The two
  pages are checked to carry the same lines.

### Looked at

- The fallback window in a private X display at 1280x800, 1760x760 and
  1920x1200, at several moments of the entrance and of the countdown, for
  strikes 1 to 3.
- The extension's page in the private headless Shell at 1280x800 with
  animations on, for strikes 1, 2 and 4, through D-Bus and through the
  programs' own client. Its log stayed free of warnings.
- The new client against the previous extension in the same Shell: the
  cooldown is shown through the older call.

### Not checked

- A real desktop session, several monitors, and a monitor with a scale other
  than 1.
- GNOME Shell 46 to 49.
- How smooth the animation is: the pictures show single moments.

## 22 December 2026 — Linux: the Ctrl+Shift+F12 shortcut removed (unreleased)

The shortcut no longer pauses the filter or dismisses the cooldown: the input
method passes it to the application like any other shortcut, the cooldown
window swallows every key, and the GNOME extension stops every event and
starts no program. Observed on Ubuntu 26.04.1 (x86-64, GNOME Shell 50.1).
Nothing was installed or switched on in the desktop session.

### Checks

- `make check`: 567 core checks, none failed.
- `make check-engine`: 32 checks in a private IBus session, passed. One of
  them presses Ctrl+Shift+F12 before and during a cooldown: the key is passed
  on, nothing is paused and the cooldown keeps running.
- `make check-settings`: 23 window checks in a private display, passed.
  Escape, F12 and Ctrl+Shift+F12 leave the cooldown window open and the
  settings unpaused.
- `tools/test-linux.sh`: 46 installation checks in a sandbox with a private
  home folder, passed; the installed tree no longer holds `bridge.json`.
- `tools/test-gnome.sh` in a private headless GNOME Shell 50.1: the extension
  loads without `bridge.json`; Show, expiry, Hide and release on disable
  passed, also through the programs' own client.
- `python3 -m unittest discover -s tests`: 286 run, all passed; 102 need a
  display or a private session and are covered by the runners above.

### Not checked

- A real desktop session, and an update over a running Shell that still holds
  the previous extension: that one keeps its shortcut until the next sign-in.
- Windows: unchanged, the shortcut is still there.

## 22 December 2026 — the Python Linux app removed; Chrome typed through the C engine (unreleased)

The Python input method, settings window and installer for Linux are gone
from the repository, and every Linux check now drives the C programs. Observed
on Ubuntu 26.04.1 (x86-64, GNOME Shell 50.1, IBus 1.5.34-rc2). Nothing was
installed or switched on in the desktop session.

### Checks

- `make check`: 567 core checks, none failed.
- `make check-engine`: 32 checks in a private IBus session, passed; again
  with the engine under AddressSanitizer and UBSan, passed. The private
  daemon now learns the input methods from the component file the installer
  writes.
- `make check-settings`: 24 window checks in a private display, passed.
- `tools/test-linux.sh`: 46 installation checks in a sandbox with a private
  home folder, passed.
- `tools/test-gnome.sh` with the programs' own client in a private headless
  GNOME Shell 50.1: availability, Show, Hide and release on disable passed.
- `python3 -m unittest discover -s tests`: 287 run, all passed, also with the
  GObject bindings made unavailable; 103 need a display or a private session
  and are covered by the runners above.

### Chrome

`tools/test-chrome.py` with Google Chrome 158 in a private X display, a fresh
profile and a private D-Bus and IBus session, Chrome using the C engine as
its input method through the GTK input module. The keys were real key
presses injected into that private display.

- **Address bar:** `chrome://ver` and Enter opened `chrome://version/`, as it
  does without the engine; 28 key events passed through the engine.
- **Text field of a page:** `assume ` arrived in the field. Typing the
  README's example swear word started the cooldown and its last key never
  reached the page. A key pressed during the cooldown was swallowed, and
  typing continued after the cooldown ended.
- **Erasing did not happen there.** The field kept the letters before the
  withheld key. Chrome did not offer the text around the cursor in this
  setup, and the engine erases only what the application confirms.

### Not checked

- Chrome under Wayland, where it reaches IBus through GNOME Shell and not
  through the GTK input module; whether erasing works there is unknown.
- Other applications, and Russian typed into Chrome.
- A real desktop session, as before.

## 22 December 2026 — 0.4.0: the download and the installer deliver the C programs

`Mute-Linux-<processor>.tar.gz` replaces the Python source archive, and
`install.sh` installs from it. Observed on Ubuntu 26.04.1 (x86-64, GNOME Shell
50.1, IBus 1.5.34-rc2) and on GitHub's Ubuntu 24.04 machines for x86-64 and
ARM64 (IBus 1.5.29, GTK 3.24.41, GLib 2.80). Nothing was installed or switched
on in a desktop session; the local desktop's input sources, extensions and
home folder were unchanged afterwards.

### Checks

- **Build workflow, once per processor on Ubuntu 24.04** (x86-64 and ARM64,
  both passed): 567 core checks; the programs built and packed; `install.sh`
  run against that download from a local server into an empty home folder
  with no session bus, then `profanity --version`, `check assume` and
  `uninstall`, with nothing left in the cache folder; then
  `tools/test-linux.sh` on the unpacked download itself, 46 checks. Two of
  the 46 are skipped on these machines because GNOME Shell's settings are not
  installed there; they run locally.
- **Every change, on Ubuntu 24.04 as well as the newest Ubuntu:** the engine's
  32 checks in a private IBus session, the 24 window checks in a private
  display and the 46 installation checks, each plain and under
  AddressSanitizer and UBSan. All passed on both.
- **What the built programs need** (read from the programs on the build
  machines): `mute-engine` and `profanity` load IBus, GLib and the C library
  and no GTK; `mute-settings` adds GTK 3. The newest C library symbols they
  use are from glibc 2.34.
- **Locally:** the packed download, unpacked, passed the 46 installation
  checks in a sandbox with a private home folder and no network. `install.sh`
  was run there against a local copy of the download: dry run (nothing
  written), install, `check assume` and `check 455` ("Allowed."), `status`
  and `doctor` (both report that no desktop input service is reachable, exit
  1), a second install over the first, and `uninstall`. Afterwards only the
  sandbox's own settings file remained.
- `tests/test_web_install.py`: 14 checks of `install.sh` against a local
  server with stand-in programs: checksum mismatch, a missing download, an
  unexpected archive layout, programs that cannot start (nothing installed,
  the missing library and the packages named), the processor choice including
  an unsupported one, the cache folder, `--enable`, `--dry-run`, `--version`
  and each downloader.
- `tests/test_packaging.py`: the archive holds exactly the eight listed files
  with fixed modes and owner, refuses links, missing files and programs for
  mixed processors, and is byte-identical when built twice.
- `python3 -m unittest discover -s tests`: 339 run, all passed; 118 of them
  need a display or a private session and are covered by the runners above.

### Measurements

Local build, x86-64, the stripped engine as it is installed, in a private
IBus session after typing a sentence:

| | C engine | Python engine (0.3.0) |
| --- | --- | --- |
| Resident memory at rest | 8.1 MiB | 35.1 MiB |
| Of which its own (private) | 1.0 MiB | 16.8 MiB |
| Time until registered with IBus | 0.013 s | about ten times longer |
| Processor time over five idle seconds | 0.0% | not re-measured |

Program sizes from the build machines: x86-64 252, 207 and 277 KB
(`profanity`, `mute-engine`, `mute-settings`), ARM64 264, 199 and 330 KB. The
published downloads are 358 KB (x86-64) and 359 KB (ARM64).

### The published release

After v0.4.0 was published, on the same Ubuntu 26.04.1 machine, inside a
sandbox with a private home folder:

- All four files of the release matched `SHA256SUMS`.
- The one-line install from the README, fetching the latest release from
  GitHub, installed Mute 0.4.0. The installed command answered `assume` and
  `455` "Allowed.", a swear word "Blocked immediately" and `ass` "Blocked when
  the word ends". `uninstall` removed the app; the cache folder was empty.
- The released x86-64 programs, built on Ubuntu 24.04, passed the 46
  installation checks here: installing, switching on through a private
  `ibus-daemon`, typing through the installed engine, switching off and
  removing.
- The ARM64 download was not run after publishing; the same build passed its
  checks on the ARM64 build machine before it was uploaded.

### Not checked

- Any of this in a real desktop session: the app was not installed or
  switched on there. `profanity on` restarting the real IBus service through
  systemd, the emergency pause by a real key press, and typing in real
  applications are unverified for the C programs.
- GNOME Shell 46 to 49 with the extension. The Ubuntu 24.04 machines ran the
  programs, IBus and GTK, not a GNOME session.
- ARM64 beyond the build machine; other distributions; a `noexec` home folder.
- Updating a real 0.3.0 installation. Replacing a Python copy was checked in
  private folders only.
- Windows is unchanged and remains unverified on a real Windows desktop.

## 22 December 2026 — the C command, settings window and installer (before 0.4.0)

`src/linux` now holds the whole Linux app in C: the engine, the `profanity`
command with its installer, and the settings and cooldown windows. At this
point the download and `install.sh` still delivered the Python app. Observed on Ubuntu
26.04.1 with GNOME Shell 50.1, IBus 1.5.34-rc2 and GTK 3; nothing was
installed or switched on in the desktop session, and its input sources,
extensions and home folder were unchanged afterwards.

### Checks

- `tools/test-linux.sh`: 46 checks, all passed. Each installs the staged
  programs into a home folder of its own and runs the real commands; half of
  them repeat in a home folder named with spaces, quotes, `%`, `$` and a
  backtick. Covered: the installed files and their contents; a copy that
  installs itself again; replacing a Python installation while keeping
  settings and dictionaries; refusing to overwrite a `profanity` command that
  is not ours; refusing an incomplete copy or a missing GTK before writing
  anything; `on` loading the engines through a restarted private
  `ibus-daemon` and switching the US and RU sources while keeping their order
  and other layouts; failed, empty and hanging restarts leaving the sources
  untouched; `off` and `uninstall` putting the sources back; the Shell
  extension lists; and the standard folder variables.
- In the same run, words were typed through a real IBus input context into
  the engine that the private daemon started from the installed folder:
  `assume`, `455` and `hello` passed, the last key of a swear word was
  withheld in the English and in the Russian source, `profanity status` then
  said "on" and the counter read one reaction.
- The same 46 checks with all three programs built under AddressSanitizer and
  UBSan, with leak detection: passed, no report.
- `MUTE_SETTINGS_PROBE=build/settings-probe tools/test-ui.sh`: 24 checks of
  the C settings and cooldown windows in a private virtual display, all
  passed, and again under the sanitizers. They cover every check of the
  Python window plus saving what the background changed meanwhile, closing
  the window while the filter starts, the pause shown in the status, and the
  cooldown ending with a pause or with the filter. GTK and GLib complaints
  stop the probe (`G_DEBUG=fatal-criticals`); none occurred.
- The same sequence of 56 commands was run through the Python and the C
  `profanity` in separate sandboxes. Output, exit status and the saved
  settings file were identical except for three intended wordings (the list
  of commands after a mistyped one, "Settings window" in place of "GTK / gi"
  in `doctor`, and `profanity install` in place of `run.py install`).
- `MUTE_MODAL_PROBE=build/modal-probe tools/test-gnome.sh` in a private
  headless GNOME Shell 50.1: the C client found the extension, showed the
  cooldown with its full-stage grab, hid it, refused a non-finite length, and
  released it on disable.
- `make check`: 567 checks of the C core (254 new ones for the interface
  texts), none failed; the ordinary Python suite still passes (332 checks,
  118 of them need the separate runners).

On this machine the installation checks and the command comparison were also
run inside a sandbox (`bwrap`) in which the home folder, `/tmp`, the session's
runtime folder and the network are replaced by empty private ones. The private
GNOME Shell check cannot start its bus there and ran without it, on its own
private bus and folders as before.

### Measured

| Measurement | C | Python |
| --- | ---: | ---: |
| `profanity check WORD`, start to finish | 3.2 ms | 69 ms |
| Peak memory of that command | 5.1 MiB | 16.8 MiB |
| Settings window open, resident memory | 92.7 MiB | 119.8 MiB |
| Of which private to the process | 16.2 MiB | 33.0 MiB |
| The whole app on disk (`build/stage`) | 788 KB | — |

The settings window exists only while it is open; most of its memory is GTK
itself. Times are medians of 30 runs; memory was read once per program.

### Not observed

- Any of the C programs in the real desktop session: not installed and not
  activated. `profanity on` restarting the real IBus service through systemd
  was replaced by the stand-in.
- The emergency pause from the GNOME extension into the C command by a real
  key press; the command line it builds is checked without a Shell, and
  `profanity pause` itself is checked.
- The fallback cooldown window opened by the engine: the installed-flow check
  has no display, so the window program exits at once there. The window is
  checked on its own.
- Other GNOME, IBus or GTK versions on this machine; the workflow builds and
  runs the checks on the GitHub runner's versions.
- Architectures other than x86-64.

## 22 December 2026 — the C input-method engine (unreleased)

`src/linux` is the IBus engine rebuilt in C on top of the C core. It is not
installed by anything yet. Observed on Ubuntu 26.04.1 with IBus 1.5.34-rc2 and
GLib from the same release; every run used a private D-Bus, a private
`ibus-daemon` and temporary folders, and the desktop's input sources were
unchanged afterwards.

### Checks

- `tools/test-ibus.sh` against the C engine: 32 checks, all passed. They are
  the same 32 that the Python engine passes, driven through a real IBus input
  context: ordinary words and numbers pass with no commit and no preedit, the
  key that completes a blocked word is withheld, erasing happens only where
  the application confirms the text, password and other non-message fields are
  never tracked, Compose sequences, the pause shortcut, reloading of settings
  and word lists, and the counters.
- The same 32 checks with the engine built under AddressSanitizer and UBSan,
  with leak detection: passed, no report.
- In these runs GLib and IBus complaints about misuse stop the engine
  (`G_DEBUG=fatal-criticals`); none occurred.

### Measured at rest

Each engine was started in the private session, used for one ordinary
sentence through an input context, and left alone for five seconds
(`tools/measure-engine.py`).

| Measurement | C engine | Python engine |
| --- | ---: | ---: |
| Resident memory | 8.1 MiB | 35.1 MiB |
| Of which private to the process | 1.0 MiB | 16.8 MiB |
| Proportional share (shared pages divided among their users) | 1.1 MiB | 18.4 MiB |
| Time from start until registered with IBus | 0.015 s | 0.19 s |
| CPU over the five idle seconds | 0.00% | 0.00% |

Most of the C engine's resident memory is GLib, GIO and IBus library pages
that other desktop programs already keep in memory.

### Not observed

- The C engine in a real desktop session, typing into real applications: it is
  not installed or activated anywhere.
- The whole-desktop cooldown and the fallback window from the C engine: the
  checks run with the display of the cooldown switched off, as the Python
  checks do. The C client of the GNOME extension is compiled but not yet
  exercised.
- IBus versions other than 1.5.34-rc2 on this machine; the workflow runs the
  checks on the GitHub runner's version.

## 22 December 2026 — the C core (unreleased)

`src/core` is the first part of the rebuild in C: the rules, typing logic,
settings, counters and word lists. The installed app does not use it yet.
Observed on Ubuntu 26.04.1 with GCC 15.2.0 and Python 3.14.4 (Unicode 16.0).
Nothing was installed or activated; every check wrote only inside a temporary
folder.

### Agreement with the Python implementation

`tools/differential.py` asks the C core and the Python modules the same
questions and reports every difference. All of these agreed:

| Compared | Comparisons |
| --- | ---: |
| The 19 rule patterns, character by character | 19 |
| Category, letter, digit and space properties of every code point | 1,114,112 |
| NFKC form and case folding of every code point | 1,112,064 |
| Normalization and preparation of generated strings | 180,000 |
| Strings from the Python tests and generated disguises, 9 configurations | 1,492,425 |
| Numbers below 20,000, finished and mid-typing | 40,000 |
| Russian word forms (1,532,628 forms), finished and mid-typing | 3,503,205 |
| `american-english` and `british-english` system dictionaries | 475,038 |
| Every typed beginning of 50,000 English and 50,000 Russian frequent words | 1,312,502 |
| Settings files, valid, odd and broken, read and written back | 3,820 |
| Word-list folders with the matcher on top, 250 generated folders | 380,500 |
| Checks of personal words | 2,605 |
| Daily counters over 300 generated histories | 10,978 |
| Cooldown lengths | 3,148 |

The settings file and the counter file written by C are byte for byte what
Python writes for the same content.

Three differences are deliberate:

- A folder named like a word list (`name.txt`) is reported as "only regular
  files are accepted"; Python says "cannot read file".
- A whole number too large for 64 bits in `paused_until` is kept as a
  floating-point number.
- In a settings or counter file, an escaped NUL or a lone surrogate inside a
  string is read as U+FFFD, and nesting deeper than 64 levels is an error.

### Checks

- `make check`: 313 checks, all passed, with GCC.
- `make check-sanitize`: the same 313 checks and 200,000 rounds of damaged
  input for every reader (UTF-8, JSON, settings, patterns, word lists) under
  AddressSanitizer and UBSan, with leak detection: no report. The comparison
  above was also run once with the sanitized build, without the 1.5-million
  Russian list. An earlier run reported one zero-length copy from a null
  pointer, which was fixed.
- The ordinary Python checks still pass: 261 run, 213 passed, 48 skipped.

### Measured

| Measurement | C core | Python core |
| --- | ---: | ---: |
| Time per judged keystroke (typing check and finished-word check) | 2.9 µs | 28.7 µs |
| Resident memory of a process holding only the core | 2.0 MiB | 16.5 MiB |

Same 24 sample texts on both sides, one process each, no input method
attached. The C library is about 160 KB of code and tables, 100 KB of which
is Unicode data.

### Not observed

- The C core inside a running input method or window: those parts are not
  rebuilt yet.
- Any compiler other than GCC 15 on this machine; Clang and the GitHub runner's
  GCC run in the workflow.
- Windows: the file layer exists for POSIX only.

## 22 December 2026 — version 0.3.0

Observed on Ubuntu 26.04.1, GNOME Shell 50.1 (Wayland), IBus 1.5.34-rc2 and
Python 3.14.4. The app was **not installed or activated** on that desktop:
the checks below ran on private buses, private displays and temporary
configuration folders. The input sources and Shell extensions of the desktop
were read before and after and were unchanged.

One exception was found and fixed during this work: a Windows worker test
reached the real settings folder and left an empty counter file there (a start
date and zero counts). The file was removed, the test now keeps its files in a
temporary folder, and `tests/test_isolation.py` repeats the ordinary checks
with an empty home folder and fails if any test writes into it.

### Checks

- **261 ordinary checks**: 213 ran and passed, 48 display/session checks are
  skipped by normal discovery and run through the runners below. 73 of the
  ordinary checks cover the Windows policy, native adapters with simulated
  Win32 calls, and the Windows settings logic. 13 cover the release installer,
  against a local server and a throwaway home folder, and the release notes.
- **32 real IBus integration checks passed** on a private D-Bus/IBus session.
  New here: ordinary words and numbers typed in immediate mode reach the
  application untouched; an ambiguous word is rejected when it ends; a blocked
  word is erased only when the application's reported text confirms it; each
  reaction is counted without reloading the rules. The harness now selects
  the engine through the global-engine call when IBus refuses the per-context
  one, as IBus 1.5.34 does.
- **16 GTK checks passed** under a private Xvfb: the earlier activation,
  status and cooldown checks, plus the new options, both interface languages,
  the pause length, the word check, rejected personal words and the counters.
  The window was rendered in English and in Russian and both screenshots were
  inspected.
- **1 GNOME Shell 50.1 runtime check passed** in a private headless Shell with
  one virtual monitor. The production extension loaded, acquired the
  full-stage modal grab, released it on expiry, and restored the overview
  search hints on disable. GNOME 46 passed the same check in October; GNOME 47
  to 49 are declared on that basis and were not run.
- **The Windows settings window was built and rendered** on Linux Tk 8.6 under
  a private Xvfb, in English and in Russian, and both screenshots were
  inspected. This shows that the window constructs and lays out; it says
  nothing about native Windows behaviour.

### Release and installer

Version 0.3.0 is the first published release. Pushing the tag `v0.3.0` ran the
release workflow on GitHub, and every job passed:

- the tag matched the code version and the changelog had its section;
- on a Windows runner with Python 3.14, the 73 Windows checks passed and
  PyInstaller built the executable;
- on an Ubuntu runner, with its system Python, the 261 ordinary checks gave the
  same result as above (213 passed, 48 skipped), the Linux package was built,
  and `install.sh` installed that package into an empty home folder with no
  session bus, after which the installed `profanity check` and
  `profanity --version` answered;
- `Mute-Linux.zip` (86,568 bytes), `Mute-Windows-x64.zip` (13,574,312 bytes),
  `install.sh` and `SHA256SUMS` were attached to the release.

Afterwards, from the published release: the downloaded `install.sh` was
byte-identical to the one in the repository and matched its line in
`SHA256SUMS`. Run in a throwaway home folder with no session bus, it passed a
dry run and then a full install: it verified the download, installed
`Mute 0.3.0`, the installed `profanity` command checked words correctly, and no
temporary file was left behind. The same rehearsal done locally before the
release also ran `profanity uninstall`, which removed every installed file.
The real desktop was unchanged after each of these.

### False-positive audit

`tools/audit.py` checks every word twice: finished, and letter by letter the
way immediate mode sees it.

| Input | Checked | Blocked as a finished word | Blocked mid-typing only |
| --- | ---: | ---: | ---: |
| Integers below 1,000,000 | 1,000,000 | 0 | 0 |
| `/usr/share/dict/american-english` | 104,334 | 117 | 0 |
| `/usr/share/dict/british-english` | 103,494 | 117 | 0 |
| English frequency list, top 50,000 | 50,000 | 147 | 0 |
| Russian frequency list, top 50,000 | 50,000 | 145 | 0 |
| Russian word forms (one audit run before the last six exceptions) | 1,532,628 | 262 | 0 |

Version 0.2.0 on the same inputs: 199 integers below 100,000 were blocked
outright and 396 more while being typed; the American dictionary had 333
words blocked only while being typed, the English frequency list 128 and the
Russian one 30.

The finished-word matches were read. They are profanity and its derivatives,
with these known exceptions that the rules still block: the names `Dick` and
`Hui`, Japanese `suki`, and Russian `хули`, `хуле`, `хуля` (forms of
"хулить"), `педерастия` and the `херить`/`похерить` family. The last six
ordinary forms found in the large Russian run (`сучья`, `сучьев`, `сучьям`,
`сучьями`, `сучьях`, `ссебя`) were added as exceptions afterwards and are
covered by unit tests; the 1.5-million-form run was not repeated after that.

This is a false-positive check. It does not measure how much profanity is
caught.

### Measured resource use

| Measurement | Observed |
| --- | ---: |
| Idle engine-runtime resident memory | 34.73 MiB |
| Idle CPU over a 5.01-second sample | 0.04% |
| Mean matcher CPU per typed prefix, 126,000 checks | 12.15 µs |
| Matcher-only peak memory | 15.58 MiB |

Version 0.2.0 measured 34.82 MiB idle on the same machine, so the higher
figure than October's comes from the newer Python and GI, not from this
version. The benchmark now times the immediate-mode path on every prefix; the
older finished-text path measured 8.11 µs per call for 0.2.0 here.

### Not observed

- Typing in ordinary applications on a live desktop with the installed source.
  In particular, which applications report the text around the cursor, and so
  allow the blocked word to be erased on Linux, is unknown.
- Anything on a Windows desktop. The released executable was built on a
  Windows runner, where the Windows checks also ran, but it was never started,
  and no Wine smoke test was made for 0.3.0.
- The installer in a real desktop session: turning the filter on after it
  (`profanity on` or `--enable`), which changes input sources and needs the
  session bus, and updating over a running older version.
- The Chrome omnibox regression (`tools/test-chrome.py`) was not re-run; its
  `websocket` module was not available.
- GNOME 47, 48 and 49.

## 22 October 2026 — version 0.2.0

The record below is the earlier one, kept as written.

Built for Ubuntu 24.04, GNOME 46, IBus 1.5.29, Python 3.12.
No model, API key, subscription, network client, keyboard-device permission,
or administrator access is used by the app.

## Checks

- **135 ordinary checks passed**, including Russian morphology, English compounds,
  transliteration, masked spellings, innocent-word regressions, custom lists,
  config validation, bounded input, composition, cooldowns, staged installation,
  activation/source mapping, immediate detection, Windows policy/native-API
  adapters with simulated calls, packaging, and truthful readiness reports.
  Thirty-seven display/session checks are skipped by normal discovery.
- **28 real IBus integration checks passed** using a private D-Bus/IBus session.
  They verify registry discovery from the installation XML, both layout metadata,
  native safe key passthrough, blocked matching keys/submission, Russian keyvals, Backspace/native
  navigation, shared cooldown, emergency pause, key-release handling, password,
  PIN, other declared nonmessage purposes and private-field bypass, focus loss without commits or penalties, invisible formatting,
  automatic dictionary reload, accented Compose input, immediate RU/EN/custom
  matching, Backspace rechecking and allowlisted longer-word prefixes. Safe
  application-name/address-prefix input and Enter emit neither preedit updates
  nor replacement text commits. Editing and clipboard/selection shortcuts keep
  their native key flow. Only a completed Compose character is committed,
  including standard Compose Space Space producing NBSP; an unsafe word still
  blocks that composed boundary.
- **9 GTK/config checks passed** under isolated Xvfb, covering missing setup,
  actual active-source status, closing settings without disabling the engine,
  asynchronous activation failure, persisted immediate mode, the English
  full-screen warning, automatic expiry, ignored Escape and emergency release.
  One configuration check also runs during ordinary discovery.
- **1 actual GNOME 46 runtime check passed** in a nested Shell on private D-Bus
  and Xvfb. The production extension acquired the full-stage keyboard/pointer
  modal grab, destroyed its actor and released the grab after expiry, accepted
  Hide safely, and acquired/released another grab. Overview search receives the
  private-input hint without password masking; actual extension disable restores
  its original hints and re-enable marks it again. A read-only state probe was
  inserted only into the temporary test copy; no input events were injected.
- **Actual Chrome 155 omnibox regression passed** with a fresh profile, private
  Xvfb, D-Bus and IBus. Native XTest keys traversed the production guard; inline
  completion stayed selected and Enter opened the completed internal URL.
  Twenty-eight real IBus key callbacks were observed. The screenshot was
  visually checked and all private test helpers were cleaned up. No normal
  browser profile/history or physical desktop input was accessed.
- Python compilation, shell syntax and whitespace checks passed.
- A local English dictionary audit checked 104,334 words for accidental matches;
  discovered innocent-word matches were added as regression cases. This is a
  false-positive check, not a representative profanity-recall measurement.

## Measured resource use

The resource measurements below are the 21 October baseline, before the native
typing compatibility change. They are retained as measured observations rather
than claimed as a new performance measurement.

| Measurement | Observed |
| --- | ---: |
| Idle engine-runtime resident memory | 23.38 MiB |
| Idle CPU over a 5.01-second sample | 0.01% |
| Mean detector CPU per call, 126,000 checks | 15.99 µs |
| Detector-only peak memory | 14.32 MiB |
| Live installed engine resident memory | 24.32 MiB |

The isolated idle measurement includes Python, GI/IBus, loaded default rules and file
watchers in a temporary configuration. It does **not** include an active desktop
bus connection, GTK popup, settings window, additional wordlists or the existing
GNOME/IBus processes. Actual memory and CPU depend on those factors. A short idle
sample and a synthetic matcher benchmark do not establish a universal ceiling.
The separate live-engine sample includes its actual desktop bus connection;
no additional CPU ticks were observed during that five-second sample. It does
not include the separate settings process, Shell, IBus daemon or an active popup.

Reproduce from the repository:

```bash
/usr/bin/python3 -m unittest discover -s tests -v
bash tools/test-ibus.sh
bash tools/test-ui.sh
bash tools/test-gnome.sh
/usr/bin/python3 tools/test-chrome.py
/usr/bin/python3 tools/benchmark.py
/usr/bin/python3 tools/measure-idle.py
```

The integration runner uses temporary sockets and temporary XDG directories.
It does not send keys to, read text from or change sources in the user's desktop.

## Windows scope

The Windows backend, settings UI, per-user installer and executable packaging
are implemented. Fifty-four Windows checks pass, using simulated Win32 API
boundaries where needed. They cover contiguous-word tracking, immediate and
completed-word rejection, modifier/shortcut behavior, focus changes, password
controls, hook readiness and cleanup, automatic startup, stop/start, settings
refresh, emergency pause/resume and safe executable/source upgrades. These are
included in ordinary discovery.

Native Windows desktop behavior has not been observed on real Windows hardware.
The actual packaged x64 GUI executable was built with Windows Python 3.14.9 and
PyInstaller 6.22.3 in an isolated Wine 11 prefix. All runtime module bytes and
the entry point matched the staged build source. The executable smoke test
passed: settings opened and closed, the English full-screen warning appeared
and expired, both background hooks became ready, and the stop event shut down
the engine cleanly. Settings and warning screenshots were visually inspected.
Wine cannot establish coverage of native elevated apps, physical monitors,
keyboard layouts or physical typing on Windows.

## Downloads

Both local release archives passed CRC verification. The Windows package
includes the real PE32+ x86-64 GUI executable and its bundled Python/Tk runtime;
no Python installation is needed by its user. The Linux source package was also
extracted and installed successfully in temporary directories, including all
IBus/desktop assets and the GNOME companion without the optional report file.

Artifacts are saved in the visible `release/` folder, which is excluded from Git.
They have not been published to a GitHub release. The manual CI workflow is
prepared; it has not been run remotely.

## Activation and limits

Installed and verified: native app, per-user desktop launcher, IBus component
registration and GNOME service configuration. Live diagnostics confirmed both
guarded sources configured, `mute-ru` selected, and the separate engine process
running independently of Settings. The updated installed source reports version
0.2.0 with filtering restored after the temporary repair pause. The existing
GNOME desktop modal component is loaded and ready. The native-typing repair is
active immediately after restarting only the IBus service; it needs no new
login. Updated Shell search-hint code is staged for the next login, since GNOME
46 cannot hot-reload the extension's JavaScript module. Ordinary safe search
typing already passes through natively without that additional exemption.

Activation loads missing engines through the user's IBus service and replaces
ordinary US/RU sources with guarded sources. The settings window reports actual
readiness and may be closed. Other keyboard layouts keep their order and can
remain selected; the status then explains how to choose a guarded source.

Not observed: typing in the user's ordinary applications after selecting the
installed source. No messages were typed or sent in Telegram during diagnostics.

There is no measured 99% recall claim. IBus compatibility and selected source
determine coverage. Clipboard insertion, other input sources and editing text
already committed remain bypasses. See the README for setup and limitations.
