# Changelog

## 0.6.1 — 24 December 2026

### Fixed

- **Linux: the cooldown page no longer slows the whole desktop.** GNOME draws
  the page in the thread that draws everything else, and the page kept that
  thread busy: the breathing glow and the running ring were painted anew for
  every frame, and the shaded background was painted at the full size of each
  monitor. On a 2560x1600 laptop screen at 240 Hz and 133 % scaling the
  desktop stood still for half a second when the page opened and for most of
  the cooldown after that. Now the ring moves once a second, together with the
  number, and the background is painted small and stretched by the graphics
  card. The animations are gone: the flying symbols, the breathing glow, the
  landing ring and the pulsing number. The colours, the counters, the strike
  label and the lines stay. The fallback window of `mute-settings` has changed
  in the same way. GNOME keeps the old page until you sign out and in again.

## 0.6.0 — 22 December 2026

### Changed

- **Windows: the app is one small program now.** `Mute.exe` is about 350 KB
  in a 210 KB download, in place of a 13.5 MB download that carried its own
  Python. It opens at once, with nothing to unpack first. While it waits for
  keys the filter holds about 2 MiB of its own memory and uses no measurable
  processor time. It needs nothing but Windows 10 or 11. Settings, word
  lists and counters stay where they were, and updating works as before: stop
  filtering, open the new download, click **Start in background**.
- **Windows: one file is the filter, the settings window and the command
  line.** `Mute.exe status`, `on`, `off`, `pause [MINUTES]`, `resume`,
  `check WORD`, `allow WORD`, `block WORD`, `forget WORD`, `words`, `stats`,
  `doctor` and `uninstall` work in a terminal and answer as `profanity` does on
  Linux; `Mute.exe --help` lists them.
- **Windows: a native settings window** in four tabs, in English and Russian.
  It opens in the middle of the screen and always fits it: on a screen too
  small for the window at its display scaling (1920x1080 at 150 % is one),
  the controls are laid out smaller instead of the Save button being cut off.
- **Windows: words typed into Mute's own settings window are not judged.**
  The two personal lists and the word check can be used while the filter
  runs; before, typing a blocked word there set the filter off.
- **Windows: nothing skips the cooldown any more.** Ctrl+Shift+F12 no longer
  dismisses it or pauses the filter, as on Linux since 0.5.0. The cooldown
  ends by itself, after 60 seconds at most. To pause the filter, use the
  Pause button in the settings window or `Mute.exe pause`. The cooldown
  screen is drawn by the filter itself and no longer names a way out.

### Removed

- The Python Windows app, `run.py` and `start-windows.cmd`. Nothing of the app
  is Python any more. From a clone, `make windows` builds `Mute.exe` on Linux.

### Not yet verified

- Everyday use on a physical Windows PC. Before a release the download is
  unpacked on a Windows machine at GitHub and a probe types and clicks at the
  real program there, but it sends its keys: a real keyboard, real
  applications such as browsers, applications running as administrator and
  several monitors have not been tried.

### For contributors

- `src/windows` holds the Windows program: `controller.c` (the key policy,
  free of any Windows interface), `guard.c` (the hooks and the worker thread),
  `overlay.c` (the cooldown screen), `settings.c`, `setup.c` and `main.c`.
  It is cross-compiled with MinGW-w64 (`make windows`) and linked statically.
- `tools/package-windows.py` packs the download and first reads the program's
  headers: it refuses a file that is not a 64-bit windowed Windows program or
  that loads a library Windows does not have by itself.
- `tests/c/windows_probe.c` drives the real `Mute.exe` on a desktop. The
  **Tests** workflow runs it on `windows-latest` for every pull request, and
  the build workflow runs it against the unpacked download before a release.
  It also measures the filter's memory and idle processor time and fails if
  either grows.
- `mute_profanity/policy.py` is the reference for the key policy; `make
  compare` feeds it and `controller.c` the same keys, mouse presses and clock.
  The rest of the Python Windows code and its tests are gone.

## 0.5.0 — 22 December 2026

### Changed

- **Linux: a cooldown page worth looking at.** The plain green screen is
  replaced by a ring that empties as the seconds run out, with the swear word
  flying apart into `#@$%&!` when the page appears. The line under the title
  changes with every reaction, and the page shows your counters: reactions
  today, in the last seven days, and your clean-day record. Quick repeats are
  labelled "Strike 2", "Strike 3", and the ring turns from amber to red. The
  page scales with the monitor, looks the same in GNOME's own lock and in the
  fallback window, and stays still when animations are switched off in the
  system settings. The page receives numbers only, never typed text. A Shell
  that still holds the previous extension shows the old dialog until the next
  sign-in.
- **Linux: a settings window with a face.** The window opens with the app's
  mark, the heading and the version number. The status line has a dot that is
  green while the filter works and amber while it is paused, and stays grey
  when the filter is off or not set up. The groups of switches have headings:
  Behavior, What to filter, Pause and interface.
- **Linux: nothing skips the cooldown any more.** Ctrl+Shift+F12 no longer
  dismisses it or pauses the filter, on the cooldown screen or anywhere else.
  A way out that is one key away took the point out of the wait. The cooldown
  still ends by itself, after 60 seconds at most. To pause the filter, use the
  Pause button in Settings or `profanity pause`. Windows keeps the shortcut
  for now.

### For contributors

- **Releases publish themselves.** Every merge into `master` that changes the
  app becomes a release once the checks pass: the version and the changelog
  heading are written by `tools/prepare-release.py`, committed as
  `Release <version>`, tagged and published. The changelog decides the number:
  `### Added`, `### Changed` or `### Removed` under `## Unreleased` raise the
  minor number, anything else the patch number. Documentation and tests alone
  publish nothing. Tags pushed by hand still work.
- The Python implementation of the Linux app is removed from the repository:
  the input method, the settings window, the installer and `install-linux.sh`.
  The Python package remains for Windows and as the reference the C core is
  compared with. On Linux, `run.py` still answers `check`, `allow`, `block`,
  `forget`, `words`, `stats`, `pause` and `resume`, and points to the C
  programs for everything else.
- The engine and window checks run against the C programs only, and the
  Chrome check drives the C engine. It now also types into a text field of a
  page: an ordinary word arrives, a swear word starts the cooldown with its
  last key withheld, and keys are swallowed until the cooldown ends.
- The GNOME extension starts no program and reads no file any more, and the
  installer no longer writes a `bridge.json` beside it. One left by an earlier
  version stays until the app is uninstalled.

## 0.4.0 — 22 December 2026

The Linux app is rebuilt in C so that it stays small. The rules, the settings
window, the commands and your saved files are the same; what changed is how
little it takes to run them.

### Changed

- **Linux: three small compiled programs instead of Python.** The input
  method, the `profanity` command and the settings window are 200 to 330 KB
  each. The download is about 360 KB and the installed app under 1 MB. Python
  is no longer needed on Linux.
- **Far less memory.** At rest the input method holds about 1 MiB of its own
  memory (8 MiB counting the system libraries it shares with other programs),
  where the Python one held about 17 MiB (35 MiB). It starts about ten times
  faster, and a command such as `profanity check` answers in about 3 ms
  instead of 70 ms. Measured on Ubuntu 26.04, x86-64.
- **Downloads for two processors:** `Mute-Linux-x86_64.tar.gz` and
  `Mute-Linux-aarch64.tar.gz`, built on Ubuntu 24.04 so that they run on it
  and on newer releases. `install.sh` picks the right one, verifies it, and
  checks that the programs start before it installs anything; if a system
  library is missing it names the packages and changes nothing.
- **Updating from 0.3.0:** run the one-line installer again. It replaces the
  Python copy and keeps your settings, word lists and counters, which are the
  same files as before. Sign out and back in once afterwards.
- The GNOME extension runs the installed program directly for the emergency
  pause.
- **Windows is unchanged in this release.** It is still the Python build; its
  C version is the next step.

### Fixed

- The total in the progress counters could read above its limit of one
  billion when a counter file was edited by hand.

### Not yet verified

- The C programs pass their checks in private IBus and GTK sessions on Ubuntu
  24.04 and 26.04 and in a private GNOME Shell 50, but they have not yet been
  used in a real desktop session. If something misbehaves, Ctrl+Shift+F12
  pauses the filter, and `profanity off` or `profanity uninstall` puts the
  ordinary input sources back.

### For contributors

- `src/core` holds the rules, typing logic, settings, counters, word lists and
  texts as a C library, compared with the Python implementation answer by
  answer; `src/linux` holds the three programs. `make stage` gathers them into
  a folder that installs itself, and `tools/package-linux.py` packs that
  folder. See [BUILDING.md](BUILDING.md).
- The Linux programs are checked by installing, switching on, typing through
  and removing the app inside private folders, on Ubuntu 24.04 and on the
  newest Ubuntu, and again under the memory detectors.

## 0.3.0 — 22 December 2026

### Fixed

- **Numbers no longer trigger the filter.** Digits used to be read as letters
  everywhere, so `455` was "ass" and `361` was "еби". A digit now stands for a
  letter only inside a word that has at least three real letters and more
  letters than digits, so a model name such as `a55` passes too.
- **Ordinary words no longer trigger it while you are still typing them.**
  Immediate mode used to react to any beginning that matched: `ass` in
  `assume`, `себ` in `себя`, `хули` in `хулиган`. It now reacts only when the
  match is settled, and judges the rest when the word ends.
- A Russian word is no longer judged by its Latin look-alikes or by a phonetic
  respelling: `соскучился` was stopped at "соск" (read as "cock") and `высшую`,
  `Шуя` and `эбби` were blocked outright. English rules need a Latin letter;
  Russian rules need a Cyrillic one.
- Ordinary words found by auditing dictionaries are allowed: `сухую`,
  `всухую`, `безухую`, `отсебятина`, `говение`, `саговник`, `Ахернар`, the
  boughs `сучья`/`сучьев`, `shiitake`, `ebbing`, `jobbing` and others.
- `a$$` and `@$$hole` are caught; `$` and `@` are read as letters next to a
  letter on either side, not only before one.
- An error inside the Linux key handler passes the key through and resets
  instead of leaving the input method stuck.
- The cooldown extension loads on GNOME 47 to 50; it declared GNOME 46 only.

### Added

- **Erase the blocked word** (on by default). Windows removes only the word
  that matched, not the whole unbroken run before it. Linux removes the word
  when the application confirms the text around the cursor, and leaves it
  alone otherwise.
- On Windows a mouse click ends the word, so clicking Send no longer bypasses
  a word that was waiting for its boundary.
- **Progress counters**: reactions today, in the last seven days and in total,
  days since the last one and the longest clean run. Dates and counts only.
  Can be turned off and reset.
- **Blocked stems**: `darn*` in My blocked words covers every word that starts
  that way.
- **Abbreviations** (`wtf`, `stfu`, `нах`, `хз` and similar) as an option, off
  by default.
- Russian words the rules used to miss: `дрочить`, `ублюдок`, `ссать` and its
  forms (`обоссать`, `ссаный`), `пидр`, `иобаный`.
- **Pause length** setting, used by the Pause button, `profanity pause` and
  Ctrl+Shift+F12. `profanity pause 30` pauses for a given number of minutes.
- Terminal commands: `check`, `allow`, `block`, `forget`, `words`, `stats`,
  `resume`, `--version`.
- Settings in **English or Russian** on both Linux and Windows, following the
  system language, with a switch. The word check, now also on Windows, says
  whether a word is blocked at once or when it ends, and by which rule.
- `tools/audit.py` lists the ordinary words and numbers the rules would block.
- **Downloads and a one-line installer.** Each release now carries
  `Mute-Linux.zip`, `Mute-Windows-x64.zip`, their checksums and `install.sh`,
  which downloads, verifies and installs the Linux version for the current
  user without sudo and leaves the filter off until it is turned on.

### Changed

- A short word that also begins ordinary words (`ass`, `cock`, `shit`, `хер`,
  `хули`) is stopped when the word ends rather than on its last letter. Longer
  forms (`asshole`, `shitty`, `хуйня`) are still stopped at once.
- A whole word in My blocked words is stopped at its boundary; use `word*` to
  stop it as soon as it is typed.
- Digit spellings shorter than three letters (`6ля`) are no longer read as
  words by the built-in rules. Add one to My blocked words to block it.
- Counters are stored in `stats.json` beside the settings. Earlier versions
  stored no statistics at all.
