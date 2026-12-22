# Changelog

## Unreleased

Nothing changes yet for an installed copy: these are the first steps of
rebuilding the app in C so that it uses far less memory.

- The detection rules, typing logic, settings, counters and word lists now
  exist as a small C library, `src/core`, checked against the Python
  implementation answer by answer. See "The C core" in
  [BUILDING.md](BUILDING.md).
- The Linux input method exists in C as well (`src/linux`). At rest it holds
  about 1 MiB of its own memory where the Python one holds about 17 MiB, and
  it starts about ten times faster. It passes the same 32 checks in a private
  IBus session as the Python engine.
- The `profanity` command, the settings window, the cooldown window and the
  installer exist in C too. Together with the engine they are three programs
  of about 250 KB each; `make stage` gathers them into a folder that installs
  itself. A command such as `profanity check` answers in about 3 ms where the
  Python one takes about 70 ms. They are checked by installing, switching on,
  typing through and removing the app inside private folders. The next step
  makes the download and the installer use them.
- The GNOME extension runs the installed program directly for the emergency
  pause; a copy installed by an earlier version keeps working.
- Fixed: the total in the progress counters could read above its limit of one
  billion when a counter file was edited by hand.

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
