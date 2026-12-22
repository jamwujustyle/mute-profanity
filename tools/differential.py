#!/usr/bin/env python3
"""Compare the C core with the Python implementation it was ported from.

Both are asked the same questions and must give the same answers:

* the rule patterns, character by character;
* the Unicode properties, NFKC form and case folding of every code point;
* normalization and preparation of generated strings;
* `detect` and `typing` for word lists, numbers, every string in the Python
  tests and generated disguises, under several configurations;
* settings files, word-list folders, the matcher that combines them, checks of
  personal words, the daily counters and cooldown lengths.

Build first (`make`), then run `python3 tools/differential.py`. Extra word
lists: `--words FILE` or `--words FILE:ENCODING`, any number of times.
`--prefixes` also checks every prefix of every listed word in typing mode.
"""

from __future__ import annotations

import argparse
import ast
import datetime
import itertools
import json
import os
import random
import subprocess
import sys
import tempfile
import unicodedata
from dataclasses import asdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from mute_profanity import config, core, stats, words  # noqa: E402
from mute_profanity import detector as reference  # noqa: E402
from mute_profanity.wordlists import WordLists  # noqa: E402

CATEGORIES = ("Cc", "Cf", "Cn", "Co", "Cs", "Ll", "Lm", "Lo", "Lt", "Lu", "Mc", "Me", "Mn",
              "Nd", "Nl", "No", "Pc", "Pd", "Pe", "Pf", "Pi", "Po", "Ps", "Sc", "Sk", "Sm", "So",
              "Zl", "Zp", "Zs")
PROFANE = ["fuck", "shit", "asshole", "bitch", "cunt", "motherfucker", "bullshit", "dickhead", "ass", "cock",
           "cum", "pussy", "nigger", "faggot", "retard", "wtf", "stfu", "arse", "wanker", "twat", "slut",
           "хуй", "блядь", "пизда", "сука", "ебать", "нахуй", "пиздец", "ебаный", "хер", "говно", "жопа",
           "мудак", "залупа", "гондон", "срать", "ссать", "дрочить", "ублюдок", "шлюха", "пидор", "педик",
           "нах", "пох", "хз", "бля", "hui", "huy", "blyad", "blyat", "suka", "pizdec", "pizda", "ebat",
           "nahuy", "mudak", "zhopa", "govno", "xer", "pidor", "dolboeb", "cyka"]
INNOCENT = ["assume", "cocktail", "shitake", "себя", "хулиган", "соскучился", "455", "361", "2024", "a55",
            "0xA55", "e6", "scunthorpe", "class", "pass", "bass", "grass", "dickens", "cucumber", "document",
            "херсон", "веб", "сухую", "педикюр", "оскорблять", "употреблять", "страхую", "hue", "huevos",
            "kherson", "hello", "world", "привет", "мир", "The", "quick", "brown", "fox", "Москва",
            "analysis", "title", "button", "Sussex", "shiitake", "peacock", "hancock", "Mishit"]
LEET = {"a": "4@", "e": "3", "i": "1!|", "o": "0", "s": "5$", "t": "7", "b": "68", "g": "9",
        "о": "0", "и": "1", "з": "3", "ч": "4", "б": "6"}
LOOKALIKES = {"a": "аα", "e": "е", "o": "оο", "p": "рρ", "c": "сϲ", "y": "у", "x": "хχ", "k": "кκ", "m": "м",
              "t": "тτ", "b": "в", "h": "н", "i": "іїι", "j": "ј", "s": "ѕ", "l": "ӏ", "d": "ԁ",
              "а": "aα", "с": "c", "е": "eё", "н": "h", "к": "kκ", "м": "m", "о": "oο", "р": "pρ", "т": "tτ",
              "х": "xχ", "у": "y", "в": "b", "и": "ijйії"}
SEPARATORS = [" ", ".", "_", "-", "*", "·", "•", "/", "\\", "~", "\t", ",", "  ", ". ", "--", "\n", "+", "'"]
MARKS = ["\u0301", "\u0308", "\u0306", "\u200b", "\u200d", "\ufeff", "\u00ad", "\u20dd", "\u0489"]
WRAPS = ["", "", "", "!", "?", ".", ",", "(", ")", "\"", "'", "...", " ", "\n", "#", "*", "<", ">", "`"]
EXOTIC = ("ǅ", "ß", "ẞ", "İ", "ı", "ﬁ", "ﬃ", "Ⅷ", "①", "²", "½", "㎏", "ｆ", "ｕ", "Ａ", "𝐟", "𝖚", "𝓬", "ⓚ", "🄰", "é",
          "ё", "й", "Ё", "Й", "ї", "Ї", "ς", "Σ", "ᾳ", "가", "각", "ᄀ", "ᅡ", "ᆨ", "٣", "३", "〇", "一", "𐐀",
          "\u0345", "\u0300", "\u0327", "\u0f71", "\u0f72", "\u0f74", "\u0f80", "\u09be", "\u09d7", "\u1161",
          "\u3099", "か", "ウ", "ｶ", "ﾞ", "\u00a0", "\u2003", "\u3000", "\u2028", "\u0085", "\x1c", "\x00", "\x7f")


def text_hex(text: str) -> str:
    return text.encode("utf-8").hex()


def answer_text(text: str) -> str:
    return f"{text_hex(text)} {len(text)}"


def answer_match(match) -> str:
    if match is None:
        return "-"
    if hasattr(match, "stem"):
        return f"list/{match.language}/{int(match.stem)}"
    return f"{match.language}/{match.category}/{match.rule_id}"


class Batch:
    """Questions for the C helper, with the Python answers they must equal."""

    def __init__(self) -> None:
        self.lines: list[str] = []
        self.expected: list[str] = []
        self.labels: list[tuple[str, str]] = []
        self.detector = reference.Detector()

    def configure(self, *, en=True, ru=True, abbreviations=False, allow=(), extra=()) -> None:
        self.detector = reference.Detector(filter_en=en, filter_ru=ru, filter_abbreviations=abbreviations,
                                           allow_words=allow, extra_words=extra)
        flags = f"{int(en)}{int(ru)}{int(abbreviations)}"
        self.lines.append("config\t" + flags + "\t" + ",".join(map(text_hex, allow)) + "\t"
                          + ",".join(map(text_hex, extra)))
        self.expected.append("ok")
        self.labels.append(("config", flags))

    def ask(self, operation: str, text: str) -> None:
        if operation == "nfkc":
            expected = answer_text(unicodedata.normalize("NFKC", text))
        elif operation == "fold":
            expected = answer_text(text.casefold())
        elif operation == "prepare":
            expected = answer_text(reference._prepare(text))
        elif operation == "detect":
            expected = answer_match(self.detector.detect(text))
        else:
            expected = answer_match(self.detector.typing(text))
        self.lines.append(f"{operation}\t{text_hex(text)}")
        self.expected.append(expected)
        self.labels.append((operation, text))

    def judge(self, text: str) -> None:
        self.ask("detect", text)
        self.ask("typing", text)

    def add(self, line: str, expected: str, label: str = "") -> None:
        """A question whose Python answer the caller worked out."""
        self.lines.append(line)
        self.expected.append(expected)
        self.labels.append((line.split("\t", 1)[0], label))


def run(helper: Path, *arguments: str, stdin: str | None = None, environment: dict | None = None) -> list[str]:
    with tempfile.TemporaryFile("w+", encoding="utf-8") as source:
        if stdin is not None:
            source.write(stdin)
            source.seek(0)
        result = subprocess.run([str(helper), *arguments], stdin=source if stdin is not None else subprocess.DEVNULL,
                                capture_output=True, text=True, check=False,
                                env={**os.environ, **(environment or {})})
    if result.returncode:
        raise SystemExit(f"{helper.name} {' '.join(arguments)} failed ({result.returncode}): {result.stderr[-400:]}")
    return result.stdout.split("\n")[:-1]


def report(name: str, pairs, total: int) -> int:
    """Print the outcome of one comparison; `pairs` yields (label, expected, got) for mismatches."""
    mismatches = list(itertools.islice(pairs, 12))
    print(f"{'ok  ' if not mismatches else 'FAIL'} {name}: {total:,} compared")
    for label, expected, got in mismatches:
        print(f"       {label}: Python {expected!r}, C {got!r}")
    return len(mismatches)


def compare_rules(helper: Path) -> int:
    rows = dict(line.split("\t", 1) for line in run(helper, "rules"))
    names = sorted(name[1:] for name, value in vars(reference).items()
                   if name.startswith(("_EN_", "_RU_", "_LAT_", "_MASK_")) and hasattr(value, "pattern"))
    bad = [(name, getattr(reference, "_" + name).pattern, rows.get(name)) for name in names
           if rows.get(name) != getattr(reference, "_" + name).pattern]
    bad += [(name, None, rows[name]) for name in rows if name not in names]
    return report("rule patterns", iter(bad), len(names))


def compare_properties(helper: Path) -> int:
    got = run(helper, "properties")

    def mismatches():
        for code in range(0x110000):
            char = chr(code)
            category = unicodedata.category(char)
            flags = (char.isalpha(), char.isdigit(), char.isalnum(), char.isspace(), category[0] in "LMN",
                     category[0] in "PS", category[0] == "C")
            expected = f"{CATEGORIES.index(category)} " + "".join(str(int(flag)) for flag in flags)
            if got[code] != expected:
                yield f"U+{code:04X}", expected, got[code]
    return report("properties of every code point", mismatches(), 0x110000)


def compare_mappings(helper: Path) -> int:
    got = run(helper, "mappings")
    codes = [code for code in range(0x110000) if not 0xD800 <= code <= 0xDFFF]

    def mismatches():
        for code, line in zip(codes, got, strict=True):
            char = chr(code)
            expected = (".".join(f"{ord(c):X}" for c in unicodedata.normalize("NFKC", char)) + " "
                        + ".".join(f"{ord(c):X}" for c in char.casefold()))
            if line != expected:
                yield f"U+{code:04X}", expected, line
    return report("NFKC and case folding of every code point", mismatches(), len(codes))


def random_text(rng: random.Random, pool: list[str]) -> str:
    return "".join(rng.choice(pool) for _ in range(rng.randint(0, 12)))


def mutate(rng: random.Random, word: str) -> str:
    chars = list(word)
    for _ in range(rng.randint(0, 3)):
        kind = rng.randrange(9)
        index = rng.randrange(len(chars)) if chars else 0
        if not chars:
            break
        if kind == 0 and chars[index].lower() in LEET:
            chars[index] = rng.choice(LEET[chars[index].lower()])
        elif kind == 1 and chars[index].lower() in LOOKALIKES:
            chars[index] = rng.choice(LOOKALIKES[chars[index].lower()])
        elif kind == 2:
            chars[index] = chars[index] * rng.randint(2, 4)
        elif kind == 3:
            chars[index] = chars[index].upper()
        elif kind == 4:
            chars.insert(index, rng.choice(SEPARATORS))
        elif kind == 5:
            chars.insert(index, rng.choice(MARKS))
        elif kind == 6:
            chars[index] = rng.choice("*#•$@!|")
        elif kind == 7:
            chars.insert(index, rng.choice("qxjфгбesaаяиы123"))
        else:
            del chars[index]
    if rng.random() < 0.15:
        chars = list(rng.choice(SEPARATORS).join(chars))
    return rng.choice(WRAPS) + "".join(chars) + rng.choice(WRAPS)


def test_strings() -> list[str]:
    """Every string written in the Python tests: the hand-picked hard cases."""
    found: dict[str, None] = {}
    for path in sorted((ROOT / "tests").glob("test_*.py")):
        for node in ast.walk(ast.parse(path.read_text(encoding="utf-8"))):
            if isinstance(node, ast.Constant) and isinstance(node.value, str) and len(node.value) <= 4000:
                try:
                    node.value.encode("utf-8")
                except UnicodeEncodeError:
                    continue
                found[node.value] = None
    return list(found)


def word_lists(specifications: list[str]) -> list[tuple[str, list[str]]]:
    lists = []
    for specification in specifications:
        name, _, encoding = specification.partition(":")
        path = Path(name)
        if not path.is_file():
            print(f"skip {name}: not found")
            continue
        words = path.read_text(encoding=encoding or "utf-8", errors="replace").split()
        lists.append((path.name, [word for word in words if "\ufffd" not in word]))
    return lists


def compare_batch(helper: Path, name: str, batch: Batch, environment: dict | None = None, normalize=None) -> int:
    got = run(helper, stdin="\n".join(batch.lines) + "\n", environment=environment)
    if normalize:
        got = [normalize(operation, answer) for (operation, _label), answer in zip(batch.labels, got)]
    if len(got) != len(batch.expected):
        print(f"FAIL {name}: {len(batch.expected):,} questions, {len(got):,} answers")
        return 1
    bad = ((f"{operation} {text!r}", expected, answer)
           for (operation, text), expected, answer in zip(batch.labels, batch.expected, got) if expected != answer)
    return report(name, bad, len(got))


def settings_documents(rng: random.Random, count: int) -> list[str]:
    """Settings files: valid, odd and broken."""
    def value(rng):
        return rng.choice([True, False, None, 0, 1, 3, 8, 60, 61, -5, 10 ** 30, 2.5, 8.0, 1e300, -1.0, "x", "ru",
                           "en", "auto", "EN", [], {}, ["a", " b ", "a", 3, None, "ф" * 200, "ok", "", "  "],
                           1766380000.25, 4102444800, float("nan"), float("inf"), "\ud83d\ude00", "тише",
                           [f"w{index}" for index in range(1100)], ["darn*", "heck", "Heck", "блин"]])
    keys = [field for field in config.Settings.__dataclass_fields__] + ["unknown", "days"]
    documents = ["", "{}", "[]", "null", "{", '{"enabled": false,}', "\ufeff{}", '{"enabled": false} x',
                 '{"cooldown_seconds": 1' + "0" * 400 + "}", '{"paused_until": 1' + "0" * 400 + "}",
                 '{"paused_until": 1e400}', '{"paused_until": -0}', '{"cooldown_seconds": -0}',
                 '{"cooldown_seconds": 12, "cooldown_seconds": 30}', '{"enabled": false, "enabled": 1}',
                 '{"allow_words": ["\\u0441\\u0443\\u043a\\u0430", "\\ud83d\\ude00x", "a\\tb", "\\/x"]}',
                 '{"allow_words": ["tab\there"]}', '{"ui_language": "r\\u0075"}', "[" * 100 + "]" * 100,
                 '{"a": ' * 70 + "1" + "}" * 70, ' \t\r\n{"pause_minutes" \n:\t7 } \n', '{"pause_minutes": 7.0}',
                 '{"pause_minutes": 1e1}', '{"pause_minutes": 07}', '{"pause_minutes": +7}', "{'enabled': false}",
                 '{"paused_until": Infinity}', '{"paused_until": -Infinity}', '{"paused_until": NaN}',
                 '{"paused_until": 12.5e2}', '{"paused_until": 1.}', '{"paused_until": .5}', '{"paused_until": 1E3}',
                 '{"paused_until": "5"}', '{"paused_until": true}', '{"paused_until": -3}']
    for _ in range(count):
        data = {rng.choice(keys): value(rng) for _ in range(rng.randint(0, 9))}
        text = json.dumps(data, ensure_ascii=rng.random() < 0.5, indent=rng.choice([None, 2]))
        if rng.random() < 0.1:
            text = text[:rng.randrange(len(text) + 1)]
        documents.append(text)
    return [document for document in documents if "\x00" not in document]


def expected_settings(document: str) -> dict:
    try:
        document.encode("utf-8")
        data = json.loads(document)
        loaded = config.validated(data) if isinstance(data, dict) else config.Settings()
    except (ValueError, TypeError, RecursionError):
        loaded = config.Settings()
    return asdict(config.validated(asdict(loaded)))


def clean_surrogates(value):
    """Lone surrogates cannot be stored as UTF-8; the C reader replaces them."""
    if isinstance(value, str):
        return "".join("\ufffd" if 0xD800 <= ord(char) <= 0xDFFF else char for char in value)
    if isinstance(value, list):
        return [clean_surrogates(item) for item in value]
    return value


def compare_settings(helper: Path, rng: random.Random, count: int) -> int:
    batch = Batch()
    for document in settings_documents(rng, count):
        try:
            sent = document.encode("utf-8").hex()
        except UnicodeEncodeError:
            continue
        expected = {key: clean_surrogates(value) for key, value in expected_settings(document).items()}
        if any("\ufffd" in word for word in expected["allow_words"] + expected["extra_words"]):
            continue   # the two readers differ on purpose here; see json.h
        # A whole number too large for 64 bits is kept as a floating-point number in C.
        expected["paused_until"] = float(expected["paused_until"])
        batch.add(f"settings\t{sent}", json.dumps(expected, sort_keys=True, ensure_ascii=False), document[:80])

    def as_data(_operation: str, answer: str) -> str:
        try:
            data = json.loads(bytes.fromhex(answer).decode("utf-8"))
            data["paused_until"] = float(data["paused_until"])
            return json.dumps(data, sort_keys=True, ensure_ascii=False)
        except (ValueError, KeyError, TypeError):
            return answer
    failures = compare_batch(helper, "settings files read and written back", batch, normalize=as_data)
    # One file must also be byte for byte what earlier versions wrote.
    sample = config.Settings(allow_words=["scunthorpe"], extra_words=["darn*", "блин"], paused_until=1766380000.25,
                             cooldown_seconds=12, ui_language="ru")
    text = json.dumps(asdict(sample), ensure_ascii=False, indent=2) + "\n"
    got = bytes.fromhex(run(helper, stdin=f"settings\t{text.encode().hex()}\n")[0]).decode("utf-8")
    failures += report("settings file format", iter([] if got == text else [("sample", text, got)]), 1)
    return failures


LIST_LINES = ["word", "Stem*", "  spaced  ", "# comment", "", "two words", "ab*", "abc*", "a*b", "**", "*", "'quoted'",
              "(paren)*", "mid-dle", "co-op*", "ünï", "ŒUVRE", "ﬁne", "x\u200by", "tab\there", "é", "e\u0301",
              "ß", "STRASSE", "123", "1*2", "...", "“smart”", "ф" * 129, "ф" * 128 + "*", "ф" * 128, "ёлка", "ЁЛКА*",
              "naïve", "#not-comment-after-space", "\ufeffbom", "dup", "dup", "DUP", "dup*", "du", "d*",
              "عربي", "日本語", "한국어", "🙂", "a🙂b", "under_score", "dot.ted", "trail.", "!lead", "x" * 3 + "*",
              "\x85", "nul\x00l", "\u2028", "caf\u00e9*", "ǅungla", "ω", "Ω*"]


def write_lists(rng: random.Random, root: Path) -> None:
    for number in range(rng.randint(0, 4)):
        lines = [rng.choice(LIST_LINES) for _ in range(rng.randint(0, 40))]
        separator = rng.choice(["\n", "\r\n", "\r", "\n", "\x0b", "\u2028", "\x1c"])
        content = separator.join(lines).encode("utf-8", errors="replace")
        if rng.random() < 0.2:
            content = b"\xef\xbb\xbf" + content
        if rng.random() < 0.08:
            content += b"\xff\xfe"
        name = rng.choice(["es", "de", "my list", "я", "x.y", ".hidden", "UPPER"]) + str(number)
        (root / (name + rng.choice([".txt", ".txt", ".txt", ".TXT", ".md", ""]))).write_bytes(content)
    if rng.random() < 0.2:
        (root / "folder.txt").mkdir()
    if rng.random() < 0.2:
        (root / "target.md").write_text("linked\n", encoding="utf-8")
        (root / "link.txt").symlink_to(root / "target.md")
    if rng.random() < 0.1:
        (root / "big.txt").write_bytes(b"word\n" * 210000)
    if rng.random() < 0.1:
        (root / "many.txt").write_text("\n".join(f"w{index}" for index in range(50200)), encoding="utf-8")
    if rng.random() < 0.1:
        (root / "noisy.txt").write_text("\n".join("two words" for _ in range(150)), encoding="utf-8")


def list_queries(rng: random.Random) -> list[str]:
    queries = []
    for _ in range(120):
        line = rng.choice(LIST_LINES).strip().rstrip("*")
        queries.append(rng.choice(["", " ", "(", "pre", "pre-", "x "]) + rng.choice([line, line.upper(), line + "s"])
                       + rng.choice(["", " ", ")", "!", "-post", " y", "ed", "\n"]))
    return queries + ["w17", "w50000", "W49999 ", "word", "words", "stemming", "sword", "co-opt", "ab", "abcd"]


def compare_lists(helper: Path, rng: random.Random, rounds: int) -> int:
    batch = Batch()
    with tempfile.TemporaryDirectory(prefix="mute-lists-") as scratch:
        for number in range(rounds):
            root = Path(scratch) / f"round{number}"
            root.mkdir()
            write_lists(rng, root)
            if rng.random() < 0.05:
                root = root / "missing"
            lists = WordLists(root)
            # A folder named like a list: Python reports that it cannot read it, C says what it is.
            errors = [error.replace("folder.txt: cannot read file.", "folder.txt: only regular files are accepted.")
                      for error in lists.reload()]
            batch.add(f"lists\t{text_hex(str(root))}",
                      " ".join([str(lists.entry_count)] + [text_hex(error) for error in errors]), str(root))
            allow = rng.sample(["word", "dup", "stemming", "ёлка", "fuck"], rng.randint(0, 2))
            extra = rng.sample(["heck*", "darn", "мир"], rng.randint(0, 2))
            settings = config.Settings(allow_words=allow, extra_words=extra, instant_trigger=rng.random() < 0.8,
                                       filter_en=rng.random() < 0.9, filter_ru=rng.random() < 0.9)
            document = json.dumps(asdict(settings), ensure_ascii=False)
            batch.add(f"settings\t{text_hex(document)}", "", "")
            matcher = core.Matcher(settings, lists)
            for text in list_queries(rng) + [mutate(rng, rng.choice(PROFANE + INNOCENT)) for _ in range(60)]:
                sent = text_hex(text)
                batch.add(f"ldetect\t{sent}", answer_match(lists.detect(text)), text)
                batch.add(f"ltyping\t{sent}", answer_match(lists.typing(text)), text)
                batch.add(f"mdetect\t{sent}", answer_match(matcher.detect(text)), text)
                batch.add(f"mtyping\t{sent}", answer_match(matcher.typing(text)), text)
                batch.add(f"completion\t{sent}", str(int(matcher.allows_completion(text))), text)
                batch.add(f"offending\t{sent}", str(matcher.offending_length(text)), text)
                verdict = core.judge(matcher, settings, text)
                batch.add(f"judge\t{sent}", f"{int(verdict.immediate)} {answer_match(verdict.match)}", text)
                batch.add(f"akey\t{sent}", answer_text(core.allow_key(text)), text)
        return compare_batch(helper, f"word-list folders and the matcher, {rounds} folders", batch,
                             normalize=lambda operation, answer: "" if operation == "settings" else answer)


def compare_words(helper: Path, rng: random.Random, count: int) -> int:
    samples = ["word", "two words", "darn*", "ab*", "a*b", "*", "", "...", "ф" * 128, "ф" * 129, "Ёлка", " pad ",
               "x\ty", "STRASSE", "ß", "123", "a1*", "abc**", "\u00a0", "tab\t", "ǅ", "İ", "ok*", "'q'"]
    batch = Batch()
    for word in samples:
        for blocked in (False, True):
            batch.add(f"wordcheck\t{int(blocked)}\t{text_hex(word)}", words.issue(word, blocked=blocked) or "", word)
    for _ in range(count):
        entries = [rng.choice(samples) for _ in range(rng.randint(0, 8))]
        if rng.random() < 0.02:
            entries = [f"w{index}" for index in range(1001)]
        blocked = rng.random() < 0.5
        try:
            expected = " ".join(["ok"] + [text_hex(word) for word in words.cleaned(entries, blocked=blocked)])
        except words.WordError as error:
            expected = error.code
        if "," in "".join(entries):
            continue
        sent = ",".join(text_hex(entry) for entry in entries)
        if any(not entry for entry in entries):
            continue   # an empty entry cannot be told from no entry in this helper's list format
        batch.add(f"wordsclean\t{int(blocked)}\t{sent}", expected, repr(entries)[:80])
    return compare_batch(helper, "checks of personal words", batch)


def compare_stats(helper: Path, rng: random.Random, rounds: int) -> int:
    """The same history of reactions written by both, compared file by file."""
    failures = 0
    planted = ["", "[]", "{", '{"days": {"2026-01-05": 3, "bad": 2, "2026-02-30": 1, "2026-01-06": 0, '
               '"2026-01-07": -4, "2026-01-08": true, "2026-01-09": 2.0, "2026-01-10": 1e9}, "total": 1, '
               '"started": "2026-01-01", "best_clean_days": 4}', '{"started": "nonsense", "total": "x"}',
               '{"days": [], "total": 99999999999, "best_clean_days": -2}', '{"days": {"2026-03-01": 99999999999}}',
               '{"days": {"2026-03-01": 1, "2026-03-01": 5}, "started": "2027-01-01"}', '{"total": 7}']
    with tempfile.TemporaryDirectory(prefix="mute-stats-") as scratch:
        mine, theirs = Path(scratch) / "python", Path(scratch) / "c"
        for root in (mine, theirs):
            (root / "mute-profanity").mkdir(parents=True)
        previous = os.environ.get("XDG_CONFIG_HOME")
        os.environ["XDG_CONFIG_HOME"] = str(mine)
        try:
            batch = Batch()
            path = stats.stats_path()

            def as_state(text: str) -> str:
                try:
                    return json.dumps(json.loads(text), sort_keys=True)
                except ValueError:
                    return text

            def state() -> str:
                return as_state(path.read_text(encoding="utf-8")) if path.exists() else "-"
            for _ in range(rounds):
                day = datetime.date(2026, 1, 1) + datetime.timedelta(days=rng.randint(0, 30))
                stats.reset()
                batch.add("reset\t0\t2026-01-01", "ok")
                if rng.random() < 0.5:
                    content = rng.choice(planted)
                    path.write_text(content, encoding="utf-8")
                    batch.add(f"put\t{text_hex(content)}", "ok", content[:60])
                for _ in range(rng.randint(1, 25)):
                    action = rng.random()
                    day += datetime.timedelta(days=rng.choice([0, 0, 0, 1, 1, 2, 5, 40, 450, -1]))
                    if action < 0.6:
                        stats.record(day)
                        batch.add(f"record\t{day.isoformat()}", "ok")
                    elif action < 0.7:
                        stats.start(day)
                        batch.add(f"start\t{day.isoformat()}", "ok")
                    elif action < 0.75:
                        stats.reset(restart=False)
                        batch.add(f"reset\t0\t{day.isoformat()}", "ok")
                    summary = stats.summary(day)
                    batch.add(f"summary\t{day.isoformat()}",
                              f"{summary.total} {summary.today} {summary.week} {summary.clean_days} "
                              f"{summary.best_clean_days} {summary.last_block or '-'} {summary.since or '-'}",
                              day.isoformat())
                    batch.add("get\t", state(), day.isoformat())
            # Written by this version, the file is also byte for byte the same.
            stats.reset()
            stats.record(datetime.date(2026, 5, 4))
            stats.record(datetime.date(2026, 5, 9))
            batch.add("reset\t0\t2026-05-04", "ok")
            batch.add("record\t2026-05-04", "ok")
            batch.add("record\t2026-05-09", "ok")
            batch.add("get\tbytes", path.read_bytes().hex(), "exact bytes")

            def as_data(operation: str, answer: str) -> str:
                if operation != "get" or answer == "-":
                    return answer
                return as_state(bytes.fromhex(answer).decode("utf-8"))
            exact = batch.expected[-1]
            got = run(helper, stdin="\n".join(batch.lines) + "\n", environment={"XDG_CONFIG_HOME": str(theirs)})
            failures += report("counter file format", iter([] if got[-1] == exact else [("bytes", exact, got[-1])]), 1)
            batch.lines.pop(), batch.expected.pop(), batch.labels.pop()
            got = [as_data(operation, answer) for (operation, _label), answer in zip(batch.labels, got[:-1])]
            bad = ((f"{operation} {label}", expected, answer)
                   for (operation, label), expected, answer in zip(batch.labels, batch.expected, got)
                   if expected != answer)
            failures += report(f"daily counters, {rounds} histories", bad, len(got))
        finally:
            if previous is None:
                del os.environ["XDG_CONFIG_HOME"]
            else:
                os.environ["XDG_CONFIG_HOME"] = previous
    return failures


def compare_cooldown(helper: Path, rng: random.Random, count: int) -> int:
    batch = Batch()
    cooldown = core.Cooldown()
    now = 1000.0
    for _ in range(count):
        if rng.random() < 0.05:
            cooldown = core.Cooldown()
            batch.add("calm\t", "ok")
        seconds, escalate = rng.randint(3, 60), rng.random() < 0.8
        now += rng.choice([0.5, 2, 9, 61, 299.5, 300, 301, 900])
        duration = cooldown.hit(config.Settings(cooldown_seconds=seconds, escalate=escalate), now)
        batch.add(f"hit\t{seconds}\t{int(escalate)}\t{now!r}", f"{duration} {cooldown.remaining(now + 1.5):.3f}",
                  f"{seconds}s at {now}")
    return compare_batch(helper, "cooldown lengths", batch)


def compare_policy(helper: Path, rng: random.Random, rounds: int) -> int:
    """Random key and mouse sequences through the Windows policy, in Python and in C."""
    import types

    from mute_profanity import windows

    kinds = ["text", "modifier", "boundary", "backspace", "navigation", "dead", "unknown"]
    clock = types.SimpleNamespace(wall=1000.0)
    real_time = windows.time
    # The Python policy reads the clock itself when rules change; give it the simulated one.
    windows.time = types.SimpleNamespace(time=lambda: clock.wall)
    batch = Batch()
    words_pool = PROFANE + INNOCENT

    def rules():
        allow = rng.sample(["assembly", "fuck", "сука", "scunthorpe"], rng.randint(0, 2))
        extra = rng.sample(["darn", "heck*", "блин", "novel*", "hello"], rng.randint(0, 2))
        paused = rng.choice([0, 0, 0, clock.wall - 5, clock.wall + 40])
        return config.Settings(enabled=rng.random() < 0.9, cooldown_seconds=rng.randint(3, 60),
                               escalate=rng.random() < 0.5, instant_trigger=rng.random() < 0.7,
                               erase_blocked=rng.random() < 0.8, filter_abbreviations=rng.random() < 0.3,
                               filter_en=rng.random() < 0.9, filter_ru=rng.random() < 0.9,
                               pause_minutes=rng.randint(1, 120), allow_words=allow, extra_words=extra,
                               paused_until=paused)

    def send_rules(settings) -> None:
        document = json.dumps(asdict(settings), ensure_ascii=False)
        batch.add("settings\t" + text_hex(document), "", "settings")
        batch.expected[-1] = None   # the echo of the settings is compared elsewhere

    def state(decision, controller) -> str:
        return (f"{int(decision.suppress)} {decision.erase} {decision.seconds} {int(decision.pause)} "
                f"{int(decision.reload)} {text_hex(controller.text)} {int(controller.erasable)}"
                f"{int(controller.suspended)} {controller.local_pause_until:.3f} {controller.cooldown.until:.3f}")

    try:
        for _ in range(rounds):
            settings = rules()
            controller = windows.Controller(settings, core.Matcher(settings))
            send_rules(settings)
            batch.add("knew\t", "ok")
            now, focus = 50.0, 1
            for _ in range(rng.randint(5, 60)):
                action = rng.random()
                now += rng.choice([0.05, 0.1, 0.3, 1, 4, 20, 70, 400])
                clock.wall += rng.choice([0.05, 0.3, 2, 30])
                if action < 0.06:
                    settings = rules()
                    explicit = rng.random() < 0.5
                    controller.update_rules(settings, core.Matcher(settings), explicit_refresh=explicit)
                    send_rules(settings)
                    batch.add(f"kupd\t{int(explicit)}\t{clock.wall!r}", "ok")
                    continue
                if action < 0.12:
                    where = rng.choice([focus, focus, 9, None])
                    can_erase = rng.random() < 0.8
                    decision = controller.pointer(None if where is None else (where, where + 1, where + 2),
                                                  can_erase=can_erase, now=now, wall_time=clock.wall)
                    batch.add(f"ptr\t{'-' if where is None else where}\t{int(can_erase)}\t{now!r}\t{clock.wall!r}",
                              state(decision, controller), "press")
                    continue
                if action < 0.17:
                    focus = rng.choice([1, 2, 3])
                word = rng.choice(words_pool) if rng.random() < 0.8 else random_text(rng, list("abcя1 .-") + MARKS)
                if rng.random() < 0.15:
                    word = word.upper()
                keys = [("text", char) for char in word]
                keys.append(rng.choice([("boundary", ""), ("boundary", ""), ("text", " "), ("text", "."),
                                        ("navigation", ""), ("text", "ab"), ("text", "😀"), ("text", "\u0301")]))
                for position in rng.sample(range(len(keys)), min(len(keys), rng.randint(0, 2))):
                    keys.insert(position, (rng.choice(kinds[1:]), ""))
                for kind, typed in keys:
                    flags = dict(down=rng.random() < 0.95, shortcut=rng.random() < 0.04,
                                 injected=rng.random() < 0.02, private=rng.random() < 0.02,
                                 can_erase=rng.random() < 0.93, emergency=rng.random() < 0.01)
                    where = None if rng.random() < 0.03 else focus
                    now += rng.choice([0.03, 0.08, 0.2])
                    event = windows.KeyEvent(text=typed, key=kind,
                                             focus=None if where is None else (where, where + 1, where + 2), **flags)
                    decision = controller.process(event, now=now, wall_time=clock.wall)
                    bits = (flags["down"] | flags["shortcut"] << 1 | flags["injected"] << 2 | flags["private"] << 3
                            | flags["can_erase"] << 4 | flags["emergency"] << 5)
                    batch.add(f"key\t{text_hex(typed)}\t{kinds.index(kind)}\t{'-' if where is None else where}"
                              f"\t{bits}\t{now!r}\t{clock.wall!r}", state(decision, controller), f"{kind} {typed!r}")
    finally:
        windows.time = real_time
    keep = [index for index, expected in enumerate(batch.expected) if expected is not None]

    def only_compared(_operation: str, answer: str) -> str:
        return answer

    got = run(helper, stdin="\n".join(batch.lines) + "\n")
    if len(got) != len(batch.expected):
        print(f"FAIL Windows key policy: {len(batch.expected):,} questions, {len(got):,} answers")
        return 1
    bad = ((f"step {index}: {batch.labels[index][1]}", batch.expected[index], got[index])
           for index in keep if batch.expected[index] != got[index])
    return report("Windows key policy, random key and mouse sequences", bad, len(keep))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--helper", type=Path, default=ROOT / "build" / "mute-ref")
    parser.add_argument("--words", action="append", default=[], metavar="FILE[:ENCODING]")
    parser.add_argument("--prefixes", action="store_true", help="typing mode for every prefix of every listed word")
    parser.add_argument("--numbers", type=int, default=20000)
    parser.add_argument("--generated", type=int, default=60000)
    parser.add_argument("--seed", type=int, default=20261222)
    arguments = parser.parse_args()
    if not arguments.helper.is_file():
        raise SystemExit(f"{arguments.helper} is missing; run `make` first.")
    header = (ROOT / "src" / "core" / "unicode_data.h").read_text(encoding="utf-8")
    tables = header.split('MUTE_UNICODE_VERSION "', 1)[1].split('"', 1)[0]
    if tables != unicodedata.unidata_version:
        raise SystemExit(f"The C tables hold Unicode {tables}, this Python has {unicodedata.unidata_version}: "
                         "the comparison needs a Python with the same version.")
    rng = random.Random(arguments.seed)
    failures = compare_rules(arguments.helper)
    failures += compare_properties(arguments.helper)
    failures += compare_mappings(arguments.helper)

    pool = list(EXOTIC) + list("abcxyzABCаяёЁ019 .-_*$@!|") + MARKS
    pool += [chr(rng.randrange(0x20, 0x3000)) for _ in range(300)]
    pool += [chr(code) for code in (rng.randrange(0x3000, 0x110000) for _ in range(300))
             if not 0xD800 <= code <= 0xDFFF]
    batch = Batch()
    for _ in range(arguments.generated):
        text = random_text(rng, pool)
        for operation in ("nfkc", "fold", "prepare"):
            batch.ask(operation, text)
    failures += compare_batch(arguments.helper, "normalization of generated strings", batch)

    seeds = PROFANE + INNOCENT
    samples = test_strings()
    generated = [mutate(rng, rng.choice(seeds)) for _ in range(arguments.generated)]
    generated += [" ".join(mutate(rng, rng.choice(seeds)) for _ in range(rng.randint(2, 6)))
                  for _ in range(arguments.generated // 6)]
    generated += [random_text(rng, pool) + rng.choice(seeds) + random_text(rng, pool)
                  for _ in range(arguments.generated // 6)]
    generated += [(rng.choice(seeds) + rng.choice(SEPARATORS)) * rng.randint(100, 400) + rng.choice(seeds)
                  for _ in range(40)]
    generated += ["x" * length + rng.choice(seeds) for length in (1019, 1020, 1021, 1023, 1024, 1025, 1100)]
    generated += [prefix + rng.choice(PROFANE) + suffix for prefix in ("", "a", "не", "1")
                  for suffix in ("", "s", "ing", "ами", "q", "1") for _ in range(8)]
    configurations = [
        dict(),
        dict(abbreviations=True),
        dict(en=False),
        dict(ru=False),
        dict(en=False, ru=False),
        dict(allow=["fuck", "сука", "Scunthorpe", "sh1t", "a$$", "f*ck"], abbreviations=True),
        dict(extra=["darn", "heck*", "блин", "фиг*", "l33t", "12345", "ab*", "x*y*", " spaced ", "ЁЛКИ*", "café",
                    "naïve*", "ǅungla"], allow=["darnit", "блинчик", "heckler"]),
        dict(extra=["hello", "мир*"], en=False),
        dict(extra=["hello", "мир*"], ru=False),
    ]
    batch = Batch()
    for configuration in configurations:
        batch.configure(**configuration)
        for text in itertools.chain(samples, generated):
            batch.judge(text)
        for word in seeds:
            for end in range(1, len(word) + 1):
                batch.judge(word[:end])
                batch.judge(word[:end].upper())
    failures += compare_batch(arguments.helper, "test strings and generated disguises, 9 configurations", batch)

    batch = Batch()
    for number in range(arguments.numbers):
        batch.judge(str(number))
    failures += compare_batch(arguments.helper, f"numbers below {arguments.numbers:,}", batch)

    for name, words in word_lists(arguments.words):
        batch = Batch()
        for word in words:
            batch.judge(word)
            if arguments.prefixes:
                for end in range(1, len(word)):
                    batch.ask("typing", word[:end])
        batch.configure(abbreviations=True)
        for word in words[::7]:
            batch.judge(word.upper())
        failures += compare_batch(arguments.helper, f"word list {name}" + (" with prefixes" if arguments.prefixes
                                                                             else ""), batch)
    failures += compare_settings(arguments.helper, rng, 4000)
    failures += compare_lists(arguments.helper, rng, 250)
    failures += compare_words(arguments.helper, rng, 3000)
    failures += compare_stats(arguments.helper, rng, 300)
    failures += compare_cooldown(arguments.helper, rng, 3000)
    failures += compare_policy(arguments.helper, rng, 6000)
    print("All comparisons agree." if not failures else f"{failures} mismatches shown above.")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
