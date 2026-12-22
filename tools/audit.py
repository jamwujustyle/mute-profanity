#!/usr/bin/python3
"""List ordinary words and numbers that the rules would block.

Feed it word lists (one word per line; anything after the first space is
ignored, so frequency lists work). Every word is checked twice: as a finished
word, and letter by letter the way the immediate reaction sees it. A word list
contains real profanity too, so read the output: innocent words belong in
``mute_profanity/innocent.py``, the rest are correct matches.

    tools/audit.py /usr/share/dict/words
    tools/audit.py --numbers 100000
    tools/audit.py --encoding cp1251 russian.txt

No input capture, no network. Nothing is written.
"""

import argparse
from collections import Counter
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from mute_profanity.config import Settings  # noqa: E402
from mute_profanity.core import Matcher  # noqa: E402


def typed_trigger(matcher, word):
    """The shortest typed beginning of ``word`` that reacts before it is finished."""
    for length in range(1, len(word) + 1):
        if matcher.typing(word[:length]):
            return word[:length]
    return None


def audit(matcher, words):
    complete, typing = [], []
    for word in words:
        if matcher.detect(word):
            complete.append(word)
        else:
            trigger = typed_trigger(matcher, word)
            if trigger:
                typing.append((word, trigger))
    return complete, typing


def read_words(path, encoding, limit):
    words = []
    with open(path, encoding=encoding, errors="replace") as source:
        for line in source:
            parts = line.split()
            if parts:
                words.append(parts[0])
            if limit and len(words) >= limit:
                break
    return words


def report(title, total, complete, typing, show):
    print(f"{title}: {total} checked")
    print(f"  blocked as a finished word: {len(complete)}")
    if complete:
        print("   ", " ".join(complete[:show]) + (" …" if len(complete) > show else ""))
    print(f"  blocked while still being typed: {len(typing)}")
    if typing:
        triggers = Counter(trigger.casefold() for _word, trigger in typing)
        print("    most common beginnings:", ", ".join(f"{t} ×{n}" for t, n in triggers.most_common(15)))
        print("   ", " ".join(word for word, _trigger in typing[:show]) + (" …" if len(typing) > show else ""))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("files", nargs="*", type=Path, help="word lists; default: /usr/share/dict/words")
    parser.add_argument("--encoding", default="utf-8")
    parser.add_argument("--limit", type=int, default=0, help="read at most this many words per file")
    parser.add_argument("--numbers", type=int, default=0, metavar="N", help="also check the integers below N")
    parser.add_argument("--show", type=int, default=200, help="how many words to print per group")
    parser.add_argument("--abbreviations", action="store_true", help="include the optional abbreviation rules")
    args = parser.parse_args(argv)
    matcher = Matcher(Settings(filter_abbreviations=args.abbreviations))
    files = args.files or ([Path("/usr/share/dict/words")] if not args.numbers else [])
    found = 0
    for path in files:
        try:
            words = read_words(path, args.encoding, args.limit)
        except OSError as error:
            print(f"{path}: {error}", file=sys.stderr)
            return 2
        complete, typing = audit(matcher, words)
        report(str(path), len(words), complete, typing, args.show)
        found += len(complete) + len(typing)
    if args.numbers:
        complete, typing = audit(matcher, [str(number) for number in range(args.numbers)])
        report(f"integers below {args.numbers}", args.numbers, complete, typing, args.show)
        found += len(complete) + len(typing)
    return 1 if found else 0


if __name__ == "__main__":
    raise SystemExit(main())
