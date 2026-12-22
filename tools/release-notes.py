#!/usr/bin/env python3
"""Print the notes for one release: how to install it, then its changelog section.

    tools/release-notes.py v0.3.0

The tag must be the version in ``mute_profanity/__init__.py`` and in
``src/core/version.h``, and the changelog must have a section for it; otherwise
nothing is printed and the exit code is 1.
The release workflow runs this first, so a mistyped tag publishes nothing.
"""

import argparse
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parent.parent
REPOSITORY = "jamwujustyle/mute-profanity"


def code_version(root: Path = ROOT) -> str:
    """The version, which the reference package and the C programs must both state."""
    stated = {}
    for name, pattern in (("mute_profanity/__init__.py", r'^__version__ = "([^"]+)"$'),
                          ("src/core/version.h", r'^#define MUTE_VERSION "([^"]+)"$')):
        match = re.search(pattern, (root / name).read_text(encoding="utf-8"), re.MULTILINE)
        if not match:
            raise ValueError(f"{name} does not state a version")
        stated[name] = match.group(1)
    if len(set(stated.values())) != 1:
        raise ValueError("The versions disagree: " + ", ".join(f"{name} says {version}"
                                                                for name, version in stated.items()))
    return next(iter(stated.values()))


def section(changelog: str, version: str) -> str:
    """The changelog text under ``## <version>``, without that heading."""
    lines = changelog.splitlines()
    heading = re.compile(rf"## {re.escape(version)}(?:\s|$)")
    start = next((index for index, line in enumerate(lines) if heading.match(line)), None)
    if start is None:
        raise ValueError(f"CHANGELOG.md has no section for {version}")
    end = next((index for index in range(start + 1, len(lines)) if lines[index].startswith("## ")), len(lines))
    body = "\n".join(lines[start + 1:end]).strip()
    if not body:
        raise ValueError(f"The CHANGELOG.md section for {version} is empty")
    return body


def notes(tag: str, repository: str = REPOSITORY, root: Path = ROOT) -> str:
    if not re.fullmatch(r"v\d+\.\d+\.\d+", tag):
        raise ValueError(f"A release tag looks like v0.3.0, not {tag}")
    version = tag[1:]
    if version != code_version(root):
        raise ValueError(f"Tag {tag} does not match version {code_version(root)} in the code")
    changes = section((root / "CHANGELOG.md").read_text(encoding="utf-8"), version)
    download = f"https://github.com/{repository}/releases/download/{tag}"
    return f"""## Install

**Ubuntu 24.04 or newer with GNOME (46 to 50), on x86-64 or ARM64**: one line, no sudo. It verifies the download, installs for your user only and leaves the filter off until you turn it on.

```bash
wget -qO- {download}/install.sh | sh -s -- --version {tag}
```

Then `profanity on` starts filtering, or open **Mute** from the applications menu. `profanity uninstall` removes it. To install and turn it on in one go, add `--enable` at the end. The Linux app is three small compiled programs; it needs no Python.

**Windows 10/11, 64-bit**: download `Mute-Windows-x64.zip`, extract it and open `Mute.exe`, then click **Start in background**. It is one small program that needs nothing else and no administrator rights. Before this release the download was unpacked on a Windows machine at GitHub, where a probe typed and clicked at the real program; everyday use on a physical PC (a real keyboard, browsers, applications running as administrator) has not been tried.

`SHA256SUMS` lists the checksum of every download.

## Changes

{changes}
"""


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("tag", help="the release tag, such as v0.3.0")
    parser.add_argument("--repository", default=REPOSITORY, help="owner/name on GitHub")
    args = parser.parse_args(argv)
    try:
        text = notes(args.tag, args.repository)
    except (OSError, ValueError) as error:
        print(f"Release notes: {error}", file=sys.stderr)
        return 1
    print(text, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
