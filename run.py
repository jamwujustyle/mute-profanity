#!/usr/bin/python3
"""Тише entry point for Windows, and the reference commands anywhere.

On Linux the app is the C programs of src/linux. There this file answers only
the commands that work on the saved files and need no running app.
"""

import argparse
import sys

COMMANDS = ("settings", "engine", "doctor", "enable", "disable", "install", "uninstall",
            "on", "off", "status", "pause", "resume", "check", "allow", "block", "forget",
            "words", "stats")
# These need the running app, which this package provides on Windows only.
APP_COMMANDS = ("settings", "engine", "doctor", "enable", "disable", "install", "uninstall",
                "on", "off", "status")
ELSEWHERE = """On Linux, Mute is the C programs: build them with `make stage` and run
build/stage/bin/profanity, or install a release. This Python entry point runs
the app on Windows; elsewhere it answers check, allow, block, forget, words,
stats, pause and resume."""
HELP = """commands:
  status              show whether the input guard is active
  on, off             turn filtering on or off
  pause [MINUTES]     pause filtering; resume ends the pause
  check WORD          say what the current rules do with a word
  allow WORD...       never block these words
  block WORD...       always block these words
  forget WORD...      remove words from both personal lists
  words               list the allowed and blocked words
  stats [--reset]     show or reset the reaction counters
  settings            open Settings (the default)
  doctor              print diagnostics
  install, uninstall  add or remove the app for this user
"""


def main(argv=None):
    from mute_profanity import __version__
    windows = sys.platform == "win32"
    parser = argparse.ArgumentParser(prog="Mute.exe" if windows else "run.py",
                                     description="Mute — offline Russian/English profanity filter",
                                     epilog=HELP, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", nargs="?", default="settings", choices=COMMANDS, metavar="command")
    parser.add_argument("arguments", nargs="*", help=argparse.SUPPRESS)
    parser.add_argument("--reset", action="store_true", help="with stats: delete the counters")
    parser.add_argument("--version", action="version", version=f"Mute {__version__}")
    parser.add_argument("--intervention", type=int, help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    takes_words = args.command in ("pause", "check", "allow", "block", "forget")
    if args.arguments and not takes_words:
        parser.error(f"{args.command} takes no further arguments")
    if args.reset and args.command != "stats":
        parser.error("--reset belongs to the stats command")
    if not windows and (args.command in APP_COMMANDS or args.intervention is not None):
        print(ELSEWHERE, file=sys.stderr)
        return 2
    if args.command in ("on", "enable", "off", "disable", "status", "pause", "resume", "check",
                        "allow", "block", "forget", "words", "stats"):
        from mute_profanity import cli
        if args.command in ("on", "enable", "off", "disable"):
            return cli.switch(args.command in ("on", "enable"))
        if args.command in ("allow", "block", "forget"):
            return cli.edit_words(args.command, args.arguments)
        if args.command in ("pause", "check"):
            return getattr(cli, args.command)(args.arguments)
        if args.command == "stats":
            return cli.statistics(args.reset)
        return getattr(cli, args.command)()
    from mute_profanity.windows_ui import main as ui_main
    if args.intervention is not None:
        return ui_main(["--intervention", str(args.intervention)])
    if args.command == "engine":
        from mute_profanity.windows import main as engine_main
        return engine_main()
    if args.command in ("install", "uninstall", "doctor"):
        from mute_profanity.windows_app import main as windows_main
        return windows_main(args.command)
    try:
        return ui_main([])
    except (ImportError, ValueError) as error:
        print(f"Mute could not open Settings: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
