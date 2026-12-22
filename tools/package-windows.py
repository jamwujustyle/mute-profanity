#!/usr/bin/env python3
"""Pack the Windows program into the release download.

    make windows
    tools/package-windows.py

`build/windows/Mute.exe` is the whole Windows app. This checks that it is a
64-bit windowed program that needs nothing beyond Windows itself, and writes
it with the README and the licence to `release/Mute-Windows-x64.zip`.
"""

import argparse
from pathlib import Path
import struct
import zipfile

ROOT = Path(__file__).resolve().parent.parent
ARCHIVE_ROOT = "Mute-Windows-x64"
PROGRAM = "Mute.exe"
OTHER_FILES = ("README.md", "LICENSE")
# What every Windows 10 and 11 has. A program that asked for anything else
# (a compiler's own runtime library, for one) would not start on a clean system.
SYSTEM_LIBRARIES = frozenset({"advapi32.dll", "comctl32.dll", "gdi32.dll", "kernel32.dll", "msvcrt.dll", "ole32.dll",
                              "shell32.dll", "user32.dll"})
X64, WINDOWED = 0x8664, 2
# One fixed date for every entry, so the same program always gives the same file.
TIMESTAMP = (2000, 1, 1, 0, 0, 0)


def inspect(program: Path) -> list[str]:
    """Check that a file is a 64-bit windowed Windows program; return the libraries it loads."""
    name = Path(program).name
    data = Path(program).read_bytes()

    def fail(reason: str):
        raise ValueError(f"{name} {reason}")

    def unpack(layout: str, offset: int):
        if offset < 0 or offset + struct.calcsize(layout) > len(data):
            fail("is cut short")
        return struct.unpack_from(layout, data, offset)

    if data[:2] != b"MZ":
        fail("is not a Windows program")
    header = unpack("<I", 0x3C)[0]
    if data[header:header + 4] != b"PE\0\0":
        fail("is not a Windows program")
    machine, section_count, _, _, _, optional_size, _ = unpack("<HHIIIHH", header + 4)
    optional = header + 24
    if machine != X64 or unpack("<H", optional)[0] != 0x20B:
        fail("is not built for 64-bit Windows")
    if unpack("<H", optional + 68)[0] != WINDOWED:
        fail("would open a console window: it is not built as a windowed program")
    sections = [unpack("<8sIIII", optional + optional_size + 40 * index) for index in range(section_count)]

    def offset_of(address: int) -> int:
        for _, virtual_size, virtual_address, raw_size, raw_offset in sections:
            if virtual_address <= address < virtual_address + max(virtual_size, raw_size):
                return raw_offset + address - virtual_address
        fail("has a damaged import table")

    imports_address = unpack("<I", optional + 112 + 8)[0]   # the second data directory
    libraries = []
    position = offset_of(imports_address) if imports_address else None
    while position is not None:
        lookup, _, _, name_address, table = unpack("<IIIII", position)
        if not (lookup or name_address or table):
            break
        start = offset_of(name_address)
        end = data.find(b"\0", start)
        if end < 0 or end - start > 255:
            fail("has a damaged import table")
        libraries.append(data[start:end].decode("ascii", "replace"))
        position += 20
    return libraries


def release_files(source: Path, program: Path) -> list[tuple[str, Path]]:
    """The files of the download, by the name each has inside it."""
    files = [(PROGRAM, Path(program)), *((name, Path(source) / name) for name in OTHER_FILES)]
    for name, path in files:
        if path.is_symlink() or not path.is_file():
            raise ValueError(f"Missing regular application file: {name}")
    libraries = inspect(program)
    foreign = sorted({library for library in libraries
                      if library.lower() not in SYSTEM_LIBRARIES and not library.lower().startswith("api-ms-win-crt-")})
    if foreign:
        raise ValueError(f"{PROGRAM} needs {', '.join(foreign)}, which Windows does not have by itself")
    return files


def package(source: Path, program: Path, output: Path) -> Path:
    output = Path(output)
    files = release_files(source, program)
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_name(output.name + ".tmp")
    try:
        with zipfile.ZipFile(temporary, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
            for name, path in files:
                entry = zipfile.ZipInfo(f"{ARCHIVE_ROOT}/{name}", date_time=TIMESTAMP)
                entry.compress_type = zipfile.ZIP_DEFLATED
                entry.external_attr = 0o644 << 16
                archive.writestr(entry, path.read_bytes(), compresslevel=9)
        temporary.replace(output)
    finally:
        temporary.unlink(missing_ok=True)
    return output


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--program", type=Path, default=ROOT / "build/windows" / PROGRAM,
                        help="the program written by `make windows`")
    parser.add_argument("--output", type=Path, default=ROOT / "release/Mute-Windows-x64.zip")
    args = parser.parse_args(argv)
    try:
        output = package(ROOT, args.program, args.output)
        libraries = inspect(args.program)
    except (OSError, ValueError) as error:
        parser.exit(1, f"Windows package: {error}\nRun `make windows` first.\n")
    print(f"{PROGRAM}: {args.program.stat().st_size} bytes, loads {', '.join(sorted(libraries, key=str.lower))}")
    print(f"Created {output} ({output.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
