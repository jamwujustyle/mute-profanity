#!/usr/bin/env python3
"""Decide whether master needs a release, and prepare it.

    tools/prepare-release.py [--date "22 December 2026"]

The release workflow runs this after the checks pass on a merge into master.
It compares the commit with the release it descends from. When only
documentation, tests, workflows or check tools changed, it prints nothing.
Otherwise it picks the next version, writes it into mute_profanity/__init__.py
and src/core/version.h, gives the changelog a section for it, and prints the
version. The workflow then commits, tags and publishes.

The changelog decides how far the version moves. An ``## Unreleased`` section
with ``### Added``, ``### Changed`` or ``### Removed`` raises the minor number
(0.4.0 to 0.5.0); anything else raises the patch number (0.4.0 to 0.4.1).
Without an Unreleased section the titles of the merged pull requests become
the section. A version set by hand in the code, with its own changelog
section, is released as it stands.
"""

import argparse
import datetime
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
TAG = re.compile(r"v(\d+)\.(\d+)\.(\d+)")
MONTHS = ("January", "February", "March", "April", "May", "June", "July",
          "August", "September", "October", "November", "December")
# What never reaches a download, so a change to it alone is no release.
QUIET_FOLDERS = ("docs/", "tests/", ".github/")
# The tools that build the downloads; the other tools only check or measure.
BUILD_TOOLS = ("tools/build-windows.py", "tools/package-linux.py", "tools/package-windows.py")
MINOR_HEADINGS = re.compile(r"^### (Added|Changed|Removed)\b", re.MULTILINE)
UNRELEASED = re.compile(r"^## Unreleased[ \t]*$", re.MULTILINE)


def parse(version: str) -> tuple:
    match = re.fullmatch(r"(\d+)\.(\d+)\.(\d+)", version)
    if not match:
        raise ValueError(f"A version looks like 0.4.0, not {version}")
    return tuple(int(part) for part in match.groups())


def text(version: tuple) -> str:
    return ".".join(str(part) for part in version)


def releasable(path: str) -> bool:
    """Whether a change to this file changes what people download."""
    if path.endswith(".md") or path.startswith(QUIET_FOLDERS):
        return False
    return not path.startswith("tools/") or path in BUILD_TOOLS


def unreleased(changelog: str) -> str | None:
    """The text of the Unreleased section, or None when there is none."""
    match = UNRELEASED.search(changelog)
    if not match:
        return None
    following = re.search(r"^## ", changelog[match.end():], re.MULTILINE)
    end = match.end() + following.start() if following else len(changelog)
    return changelog[match.end():end].strip()


def has_section(changelog: str, version: str) -> bool:
    return re.search(rf"^## {re.escape(version)}(?:\s|$)", changelog, re.MULTILINE) is not None


def next_version(newest: tuple, changes: str) -> tuple:
    major, minor, patch = newest
    if MINOR_HEADINGS.search(changes):
        return (major, minor + 1, 0)
    return (major, minor, patch + 1)


def merged_titles(log: str) -> list:
    """Changelog lines from ``git log --first-parent --format=%s%x1f%b%x1e``."""
    entries = []
    for record in log.split("\x1e"):
        if not record.strip():
            continue
        subject, _, body = record.strip("\n").partition("\x1f")
        pull = re.match(r"Merge pull request #(\d+) from ", subject)
        if pull:
            title = next((line.strip() for line in body.splitlines() if line.strip()), "")
            entries.append(f"- {title or subject} (#{pull.group(1)})")
        elif not subject.startswith("Merge "):
            entries.append(f"- {subject}")
    return entries


def roll(changelog: str, version: str, date: str, entries: list) -> str:
    """Turn the Unreleased section into this version's, or add one from entries."""
    heading = f"## {version} — {date}"
    if unreleased(changelog):
        return UNRELEASED.sub(heading, changelog, count=1)
    changelog = UNRELEASED.sub("", changelog, count=1)
    body = "\n".join(entries) or "- Maintenance."
    first = re.search(r"^## ", changelog, re.MULTILINE)
    at = first.start() if first else len(changelog)
    head = changelog[:at].rstrip("\n") + "\n\n"
    rest = changelog[at:].lstrip("\n")
    return head + f"{heading}\n\n{body}\n" + ("\n" + rest if rest else "")


def write_version(root: Path, version: str) -> None:
    numbers = ",".join(str(part) for part in parse(version)) + ",0"
    # The four numbers are for the details of the Windows program.
    for name, pattern, replacement, required in (
            ("mute_profanity/__init__.py", r'^__version__ = "[^"]+"$', f'__version__ = "{version}"', True),
            ("src/core/version.h", r'^#define MUTE_VERSION "[^"]+"$', f'#define MUTE_VERSION "{version}"', True),
            ("src/core/version.h", r"^#define MUTE_VERSION_NUMBERS [0-9, ]+$",
             f"#define MUTE_VERSION_NUMBERS {numbers}", False)):
        path = root / name
        content = path.read_text(encoding="utf-8")
        updated, count = re.subn(pattern, replacement, content, count=1, flags=re.MULTILINE)
        if required and count != 1:
            raise ValueError(f"{name} does not state a version")
        path.write_text(updated, encoding="utf-8")


def code_version(root: Path) -> str:
    match = re.search(r'^#define MUTE_VERSION "([^"]+)"$',
                      (root / "src/core/version.h").read_text(encoding="utf-8"), re.MULTILINE)
    if not match:
        raise ValueError("src/core/version.h does not state a version")
    return match.group(1)


def git(root: Path, *arguments: str) -> str:
    return subprocess.run(["git", *arguments], cwd=root, check=True, capture_output=True,
                          text=True, encoding="utf-8").stdout


def tags(root: Path, *selection: str) -> list:
    found = []
    for name in git(root, "tag", "--list", "v*", *selection).split():
        match = TAG.fullmatch(name)
        if match:
            found.append((tuple(int(part) for part in match.groups()), name))
    return sorted(found)


def prepare(root: Path, date: str) -> str | None:
    """Prepare the release and return its version, or None when nothing changed."""
    every = tags(root)
    reachable = tags(root, "--merged", "HEAD")
    base = reachable[-1][1] if reachable else None
    if base:
        changed = git(root, "diff", "--name-only", base, "HEAD").splitlines()
        if not any(releasable(path) for path in changed):
            return None
    changelog_path = root / "CHANGELOG.md"
    changelog = changelog_path.read_text(encoding="utf-8")
    newest = every[-1][0] if every else (0, 0, 0)
    stated = code_version(root)
    if parse(stated) > newest and has_section(changelog, stated):
        return stated
    changes = unreleased(changelog)
    entries = []
    if not changes:
        span = f"{base}..HEAD" if base else "HEAD"
        entries = merged_titles(git(root, "log", "--first-parent", "--format=%s%x1f%b%x1e", span))
    version = text(next_version(newest, changes or ""))
    write_version(root, version)
    changelog_path.write_text(roll(changelog, version, date, entries), encoding="utf-8")
    return version


def today() -> str:
    day = datetime.datetime.now(datetime.timezone.utc).date()
    return f"{day.day} {MONTHS[day.month - 1]} {day.year}"


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--date", default=None, help="the date for the changelog heading")
    args = parser.parse_args(argv)
    try:
        version = prepare(ROOT, args.date or today())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"Prepare release: {error}", file=sys.stderr)
        return 1
    if version is None:
        print("Prepare release: only documentation, tests or check tools changed; nothing to release",
              file=sys.stderr)
    else:
        print(version)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
