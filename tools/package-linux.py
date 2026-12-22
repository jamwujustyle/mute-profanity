#!/usr/bin/env python3
"""Pack the staged Linux app into the release download.

    make stage CFLAGS=-O2
    tools/package-linux.py

`build/stage` is the app as a folder that installs itself. This writes it to
`release/Mute-Linux-<architecture>.tar.gz`, the file `install.sh` downloads.
Only the files named here are packed, whatever else the folder holds.
"""

import argparse
import gzip
import io
from pathlib import Path
import struct
import tarfile

ROOT = Path(__file__).resolve().parent.parent
ARCHIVE_ROOT = "Mute-Linux"
PROGRAMS = ("bin/profanity", "bin/mute-engine", "bin/mute-settings")
OTHER_FILES = ("assets/mute-profanity.svg", "assets/gnome-extension/metadata.json",
               "assets/gnome-extension/extension.js", "README.md", "LICENSE")
# The processors a download exists for, by the machine number in a program's header.
ARCHITECTURES = {62: "x86_64", 183: "aarch64"}
# One fixed date for every entry, so the same programs always give the same file.
TIMESTAMP = 946684800  # 1 January 2000


def architecture(program: Path) -> str:
    """The processor a compiled program is for, read from its ELF header."""
    with Path(program).open("rb") as file:
        header = file.read(20)
    if len(header) < 20 or header[:4] != b"\x7fELF":
        raise ValueError(f"Not a compiled program: {Path(program).name}")
    byte_order = "<" if header[5] == 1 else ">"
    machine = struct.unpack(byte_order + "H", header[18:20])[0]
    if machine not in ARCHITECTURES:
        raise ValueError(f"No download exists for the processor of {Path(program).name} (machine {machine})")
    return ARCHITECTURES[machine]


def release_files(stage: Path) -> list[Path]:
    """The files of the download; each must be an ordinary file, never a link."""
    stage = Path(stage)
    result = []
    for name in (*PROGRAMS, *OTHER_FILES):
        path = stage / name
        if path.is_symlink() or not path.is_file():
            raise ValueError(f"Missing regular application file: {name}")
        if any(parent.is_symlink() for parent in path.parents if stage in parent.parents or parent == stage):
            raise ValueError(f"A folder of {name} is a link")
        result.append(path)
    if len({architecture(stage / name) for name in PROGRAMS}) != 1:
        raise ValueError("The programs are built for different processors")
    return result


def staged_architecture(stage: Path) -> str:
    return architecture(Path(stage) / PROGRAMS[0])


def package(stage: Path, output: Path) -> Path:
    stage, output = Path(stage), Path(output)
    files = release_files(stage)
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_name(output.name + ".tmp")

    def entry(name: str, mode: int, kind: bytes, size: int = 0) -> tarfile.TarInfo:
        info = tarfile.TarInfo(name)
        info.mode, info.type, info.size, info.mtime = mode, kind, size, TIMESTAMP
        info.uid = info.gid = 0
        info.uname = info.gname = ""
        return info

    try:
        with temporary.open("wb") as raw:
            with gzip.GzipFile(filename="", mode="wb", fileobj=raw, compresslevel=9, mtime=0) as compressed:
                with tarfile.open(fileobj=compressed, mode="w", format=tarfile.USTAR_FORMAT) as archive:
                    folders = {ARCHIVE_ROOT}
                    for path in files:
                        parent = path.relative_to(stage).parent
                        while parent != Path("."):
                            folders.add(f"{ARCHIVE_ROOT}/{parent.as_posix()}")
                            parent = parent.parent
                    for folder in sorted(folders):
                        archive.addfile(entry(folder, 0o755, tarfile.DIRTYPE))
                    for path in sorted(files, key=lambda item: item.relative_to(stage).as_posix()):
                        relative = path.relative_to(stage).as_posix()
                        content = path.read_bytes()
                        mode = 0o755 if relative in PROGRAMS else 0o644
                        archive.addfile(entry(f"{ARCHIVE_ROOT}/{relative}", mode, tarfile.REGTYPE, len(content)),
                                        io.BytesIO(content))
        temporary.replace(output)
    finally:
        temporary.unlink(missing_ok=True)
    return output


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--stage", type=Path, default=ROOT / "build/stage", help="the folder written by `make stage`")
    parser.add_argument("--output", type=Path, help="default: release/Mute-Linux-<architecture>.tar.gz")
    args = parser.parse_args(argv)
    try:
        output = args.output or ROOT / f"release/Mute-Linux-{staged_architecture(args.stage)}.tar.gz"
        output = package(args.stage, output)
    except (OSError, ValueError) as error:
        parser.exit(1, f"Linux package: {error}\nRun `make stage CFLAGS=-O2` first.\n")
    print(f"Created {output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
