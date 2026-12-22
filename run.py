#!/usr/bin/python3
"""Тише entry point. GUI libraries are imported only by GUI/engine commands."""

import argparse
import sys

COMMANDS = ("settings", "engine", "doctor", "enable", "disable", "install", "uninstall",
            "on", "off", "status", "pause", "resume", "check", "allow", "block", "forget",
            "words", "stats")
HELP = """commands:
  status              show whether the input guard is active (the default in a terminal)
  on, off             turn filtering on or off
  pause [MINUTES]     pause filtering; resume ends the pause
  check WORD          say what the current rules do with a word
  allow WORD...       never block these words
  block WORD...       always block these words
  forget WORD...      remove words from both personal lists
  words               list the allowed and blocked words
  stats [--reset]     show or reset the reaction counters
  settings            open Settings
  doctor              print diagnostics
  install, uninstall  add or remove the app for this user
"""


def ui_main(arguments):
    if sys.platform == "win32":
        from mute_profanity.windows_ui import main
    else:
        from mute_profanity.ui import main
    return main(arguments)


def main(argv=None):
    from mute_profanity import __version__
    parser = argparse.ArgumentParser(prog="Mute.exe" if sys.platform == "win32" else "profanity",
                                     description="Mute — offline Russian/English profanity filter",
                                     epilog=HELP, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", nargs="?", default="settings", choices=COMMANDS, metavar="command")
    parser.add_argument("arguments", nargs="*", help=argparse.SUPPRESS)
    parser.add_argument("--reset", action="store_true", help="with stats: delete the counters")
    parser.add_argument("--version", action="version", version=f"Mute {__version__}")
    parser.add_argument("--ibus", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--intervention", type=int, help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    takes_words = args.command in ("pause", "check", "allow", "block", "forget")
    if args.arguments and not takes_words:
        parser.error(f"{args.command} takes no further arguments")
    if args.reset and args.command != "stats":
        parser.error("--reset belongs to the stats command")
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
    if args.intervention is not None:
        return ui_main(["--intervention", str(args.intervention)])
    if args.command == "engine":
        if sys.platform == "win32":
            from mute_profanity.windows import main as engine_main
        else:
            from mute_profanity.engine import main as engine_main
        return engine_main()
    if sys.platform == "win32" and args.command in ("install", "uninstall", "doctor"):
        from mute_profanity.windows_app import main as windows_main
        return windows_main(args.command)
    if args.command in ("install", "uninstall"):
        from mute_profanity.install import main as install_main
        return install_main(args.command)
    if args.command == "doctor":
        from mute_profanity.desktop import main as desktop_main
        return desktop_main(args.command)
    try:
        return ui_main([])
    except (ImportError, ValueError) as error:
        print(f"Mute could not open Settings: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
