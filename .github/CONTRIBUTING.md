# Contributing to Mute

Thanks for helping. This is a small personal project, so the process is light.

## Report a word

The most useful reports are an ordinary word that got blocked and a swear word
that got through.

1. Run `profanity check <word>` and copy what it prints. In a clone, use
   `/usr/bin/python3 run.py check <word>`; it saves nothing.
2. [Open an issue](https://github.com/jamwujustyle/mute-profanity/issues/new/choose)
   with the form that fits.

Until a fix is released you can settle the word yourself with
`profanity allow <word>` or `profanity block <word>`.

## Change the code

- At run time the app uses only the Python standard library, plus the system
  GTK and IBus bindings on Ubuntu. Please do not add dependencies.
- Run the ordinary checks before opening a pull request:

  ```bash
  /usr/bin/python3 -m unittest discover -s tests
  ```

- If you touched the input method, the settings window or the GNOME companion,
  also run the runner that covers it: `tools/test-ibus.sh`, `tools/test-ui.sh`
  or `tools/test-gnome.sh`. They need `xvfb-run` and start private buses and
  displays. [BUILDING.md](../BUILDING.md) describes them.
- A change to a detection rule needs a test in `tests/test_detector.py` and a
  run of `tools/audit.py` against an ordinary word list. An ordinary word the
  rule would block belongs in `mute_profanity/innocent.py` with its own test.
- Tests must not touch the real desktop. They use temporary home folders, and
  `tests/test_isolation.py` fails when a test writes into the real one.
- Describe anything a user would notice in [CHANGELOG.md](../CHANGELOG.md).

Every pull request runs the ordinary checks on Ubuntu and the Windows checks on
Windows.

## Security and privacy problems

Please do not open a public issue for these. See [SECURITY.md](SECURITY.md).
