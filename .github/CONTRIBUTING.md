# Contributing to Mute

Thanks for helping. This is a small personal project, so the process is light.

## Report a word

The most useful reports are an ordinary word that got blocked and a swear word
that got through.

1. Run `profanity check <word>` and copy what it prints; it saves nothing. In
   a clone, `/usr/bin/python3 run.py check <word>` gives the same answer.
2. [Open an issue](https://github.com/jamwujustyle/mute-profanity/issues/new/choose)
   with the form that fits.

Until a fix is released you can settle the word yourself with
`profanity allow <word>` or `profanity block <word>`.

## Change the code

- The Linux app is C (`src/core`, `src/linux`) and uses only libc and the
  system GTK 3, GLib and IBus libraries. The Windows app is Python and uses
  only the standard library. Please do not add dependencies.
- Run the ordinary checks before opening a pull request:

  ```bash
  make check
  /usr/bin/python3 -m unittest discover -s tests
  ```

- If you touched the input method, the settings window, the installer or the
  GNOME companion, also run the check that covers it: `make check-engine`,
  `make check-settings`, `make check-linux` or `tools/test-gnome.sh`. They
  need `xvfb-run` and start private buses, displays and home folders.
  [BUILDING.md](../BUILDING.md) describes them.
- The rules exist twice, in C and in Python, and `make compare` fails until
  the two agree. A change to a detection rule goes into
  `mute_profanity/detector.py` and `src/core/detector.c`, with a test in
  `tests/test_detector.py` and a run of `tools/audit.py` against an ordinary
  word list. An ordinary word the rule would block belongs in
  `mute_profanity/innocent.py` and `src/core/innocent.h` with its own test.
- Tests must not touch the real desktop. They use temporary home folders, and
  `tests/test_isolation.py` fails when a test writes into the real one.
- Describe anything a user would notice in [CHANGELOG.md](../CHANGELOG.md),
  under `## Unreleased` at the top. Merging publishes a release: `### Added`,
  `### Changed` or `### Removed` raise the minor number (0.4.0 to 0.5.0),
  anything else the patch number (0.4.0 to 0.4.1).
  Changes to documentation or tests alone publish nothing. See
  [BUILDING.md](../BUILDING.md#publishing-a-release).

Every pull request runs all of these on Ubuntu, and the Windows checks on
Windows.

## Security and privacy problems

Please do not open a public issue for these. See [SECURITY.md](SECURITY.md).
