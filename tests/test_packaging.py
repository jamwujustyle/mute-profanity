import importlib.util
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import unittest
import zipfile


ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("package_linux", ROOT / "tools/package-linux.py")
package_linux = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package_linux)
windows_spec = importlib.util.spec_from_file_location("package_windows", ROOT / "tools/package-windows.py")
package_windows = importlib.util.module_from_spec(windows_spec)
windows_spec.loader.exec_module(package_windows)


def program(machine=62, *, little=True) -> bytes:
    """The start of a compiled program for one processor; enough for the packager to read."""
    order = "<" if little else ">"
    return b"\x7fELF\x02" + (b"\x01" if little else b"\x02") + b"\x01" + bytes(9) + struct.pack(order + "HH", 2, machine) \
        + b"synthetic program"


def windows_program(libraries=("KERNEL32.dll", "USER32.dll", "msvcrt.dll"), *, machine=0x8664, windowed=True) -> bytes:
    """A Windows program reduced to its headers and the list of libraries it loads."""
    names = b"".join(library.encode("ascii") + b"\0" for library in libraries)
    table, address, name_at = b"", 0x1000, 20 * (len(libraries) + 1)
    for library in libraries:
        table += struct.pack("<IIIII", 0, 0, 0, address + name_at, address + 0x800)
        name_at += len(library) + 1
    section = table + bytes(20) + names
    optional = bytearray(240)
    struct.pack_into("<H", optional, 0, 0x20B)
    struct.pack_into("<H", optional, 68, 2 if windowed else 3)
    struct.pack_into("<II", optional, 112 + 8, address, len(table) + 20)
    headers = (b"MZ" + bytes(58) + struct.pack("<I", 64) + b"PE\0\0"
               + struct.pack("<HHIIIHH", machine, 1, 0, 0, 0, len(optional), 0x22) + bytes(optional)
               + struct.pack("<8sIIII", b".idata", len(section), address, len(section), 0x200) + bytes(16))
    return headers.ljust(0x200, b"\0") + section


class PackagingTests(unittest.TestCase):
    def stage(self, root, machine=62):
        for name in package_linux.PROGRAMS:
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_bytes(program(machine))
        for name in package_linux.OTHER_FILES:
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_text(name, encoding="utf-8")
        return root

    def test_archive_holds_exactly_the_app_with_runnable_programs(self):
        with tempfile.TemporaryDirectory(prefix="Mute package ") as directory:
            root = self.stage(Path(directory) / "stage")
            for name in (".git/config", "private/key", "bin/engine-probe", "bin/.hidden", "assets/.private/secret.txt",
                         "assets/gnome-extension/bridge.json", "VERIFICATION.md", "run.py"):
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text("PRIVATE", encoding="utf-8")
            output = Path(directory) / "release/Mute-Linux-x86_64.tar.gz"
            package_linux.package(root, output)
            with tarfile.open(output) as archive:
                members = {member.name: member for member in archive.getmembers()}
                files = {name for name, member in members.items() if member.isfile()}
                expected = {*package_linux.PROGRAMS, *package_linux.OTHER_FILES}
                self.assertEqual(files, {f"Mute-Linux/{name}" for name in expected})
                self.assertEqual({name for name, member in members.items() if member.isdir()},
                                 {"Mute-Linux", "Mute-Linux/bin", "Mute-Linux/assets", "Mute-Linux/assets/gnome-extension"})
                self.assertEqual(len(members), len(files) + 4, "Only files and folders belong in the download")
                for name, member in members.items():
                    wanted = 0o755 if member.isdir() or name.removeprefix("Mute-Linux/") in package_linux.PROGRAMS else 0o644
                    self.assertEqual(member.mode, wanted, name)
                    self.assertEqual((member.uid, member.gid, member.uname, member.gname), (0, 0, "", ""))
                self.assertTrue(all(b"PRIVATE" not in archive.extractfile(name).read() for name in files))
                self.assertEqual(archive.extractfile("Mute-Linux/bin/profanity").read(), program())
            original = output.read_bytes()
            for name in package_linux.PROGRAMS:
                os.utime(root / name, (1, 1))
            package_linux.package(root, output)
            self.assertEqual(original, output.read_bytes(), "The same programs must give the same download")

    def test_download_is_named_after_the_processor_of_its_programs(self):
        with tempfile.TemporaryDirectory() as directory:
            for machine, name in ((62, "x86_64"), (183, "aarch64")):
                with self.subTest(name=name):
                    root = self.stage(Path(directory) / name, machine)
                    self.assertEqual(package_linux.staged_architecture(root), name)
            root = Path(directory) / "x86_64"
            (root / "bin/mute-engine").write_bytes(program(183))
            with self.assertRaisesRegex(ValueError, "different processors"):
                package_linux.package(root, Path(directory) / "mixed.tar.gz")
            (root / "bin/mute-engine").write_bytes(program(243))
            with self.assertRaisesRegex(ValueError, "No download exists for the processor"):
                package_linux.package(root, Path(directory) / "other.tar.gz")
            (root / "bin/mute-engine").write_text("#!/bin/sh\n", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "Not a compiled program"):
                package_linux.package(root, Path(directory) / "script.tar.gz")
            self.assertEqual(package_linux.architecture(self.write(Path(directory) / "big", program(62, little=False))),
                             "x86_64")

    def write(self, path, content):
        path.write_bytes(content)
        return path

    @unittest.skipUnless(hasattr(os, "symlink"), "symlinks unavailable")
    def test_archive_refuses_links_and_missing_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = self.stage(Path(directory) / "stage")
            secret = Path(directory) / "secret.txt"
            secret.write_text("PRIVATE", encoding="utf-8")
            (root / "LICENSE").unlink()
            (root / "LICENSE").symlink_to(secret)
            with self.assertRaisesRegex(ValueError, "LICENSE"):
                package_linux.package(root, Path(directory) / "link.tar.gz")
            (root / "LICENSE").unlink()
            with self.assertRaisesRegex(ValueError, "LICENSE"):
                package_linux.package(root, Path(directory) / "missing.tar.gz")
            (root / "LICENSE").write_text("LICENSE", encoding="utf-8")
            elsewhere = self.stage(Path(directory) / "elsewhere")
            shutil.rmtree(root / "bin")
            (root / "bin").symlink_to(elsewhere / "bin")
            with self.assertRaisesRegex(ValueError, "is a link"):
                package_linux.package(root, Path(directory) / "folder.tar.gz")
            self.assertEqual(sorted(path.name for path in Path(directory).glob("*.tar.gz*")), [])

    def test_command_line_reports_a_missing_stage(self):
        with tempfile.TemporaryDirectory() as directory:
            result = subprocess.run([sys.executable, str(ROOT / "tools/package-linux.py"), "--stage", directory],
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 1)
            self.assertIn("make stage", result.stderr)
            root = self.stage(Path(directory) / "stage", 183)
            output = Path(directory) / "out/app.tar.gz"
            result = subprocess.run([sys.executable, str(ROOT / "tools/package-linux.py"), "--stage", str(root),
                                     "--output", str(output)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertTrue(output.is_file())

    def windows_source(self, root, program=None):
        source = root / "source"
        source.mkdir()
        for name in ("README.md", "LICENSE", "BUILDING.md", "VERIFICATION.md", "private-key.txt"):
            (source / name).write_text(name, encoding="utf-8")
        built = root / "build" / "Mute.exe"
        built.parent.mkdir()
        built.write_bytes(windows_program() if program is None else program)
        return source, built

    def test_windows_download_holds_the_program_the_readme_and_the_licence_only(self):
        with tempfile.TemporaryDirectory(prefix="Mute Windows package ") as directory:
            root = Path(directory)
            source, built = self.windows_source(root)
            archive_path = package_windows.package(source, built, root / "out/Mute-Windows-x64.zip")
            with zipfile.ZipFile(archive_path) as archive:
                self.assertEqual(archive.namelist(), ["Mute-Windows-x64/Mute.exe", "Mute-Windows-x64/README.md",
                                                      "Mute-Windows-x64/LICENSE"])
                self.assertIsNone(archive.testzip())
                self.assertEqual(archive.read("Mute-Windows-x64/Mute.exe"), built.read_bytes())
                self.assertEqual(archive.read("Mute-Windows-x64/LICENSE"), b"LICENSE")
            self.assertFalse(list((root / "out").glob("*.tmp")))
            # The same program gives the same download, byte for byte, whenever it is packed.
            first = archive_path.read_bytes()
            os.utime(built, (1, 1))
            self.assertEqual(package_windows.package(source, built, root / "again.zip").read_bytes(), first)

    def test_windows_packager_reads_which_libraries_the_program_loads(self):
        with tempfile.TemporaryDirectory() as directory:
            built = Path(directory) / "Mute.exe"
            built.write_bytes(windows_program(("ADVAPI32.dll", "COMCTL32.dll", "ole32.dll")))
            self.assertEqual(package_windows.inspect(built), ["ADVAPI32.dll", "COMCTL32.dll", "ole32.dll"])
            built.write_bytes(windows_program(()))
            self.assertEqual(package_windows.inspect(built), [])

    def test_windows_packager_refuses_what_would_not_run_on_a_clean_system(self):
        refused = {
            "not a Windows program": b"\x7fELF synthetic Linux program",
            "is cut short": windows_program()[:100],
            "64-bit": windows_program(machine=0x14C),
            "console window": windows_program(windowed=False),
            "libgcc_s_seh-1.dll, libwinpthread-1.dll": windows_program(("KERNEL32.dll", "libwinpthread-1.dll",
                                                                        "libgcc_s_seh-1.dll")),
        }
        for reason, program in refused.items():
            with self.subTest(reason=reason), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                source, built = self.windows_source(root, program)
                with self.assertRaisesRegex(ValueError, reason):
                    package_windows.package(source, built, root / "out.zip")
                self.assertFalse((root / "out.zip").exists())
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, built = self.windows_source(root)
            (source / "LICENSE").unlink()
            with self.assertRaisesRegex(ValueError, "LICENSE"):
                package_windows.package(source, built, root / "out.zip")
            # The C runtime that newer compilers use is part of Windows 10 and 11 as well.
            (source / "LICENSE").write_text("LICENSE", encoding="utf-8")
            built.write_bytes(windows_program(("KERNEL32.dll", "api-ms-win-crt-runtime-l1-1-0.dll")))
            self.assertTrue(package_windows.package(source, built, root / "out.zip").is_file())

    def test_windows_packager_command_says_what_to_build_first(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            result = subprocess.run([sys.executable, str(ROOT / "tools/package-windows.py"), "--program",
                                     str(root / "absent/Mute.exe"), "--output", str(root / "out.zip")],
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 1)
            self.assertIn("make windows", result.stderr)
            built = root / "Mute.exe"
            built.write_bytes(windows_program())
            result = subprocess.run([sys.executable, str(ROOT / "tools/package-windows.py"), "--program", str(built),
                                     "--output", str(root / "out.zip")], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("KERNEL32.dll", result.stdout)
            with zipfile.ZipFile(root / "out.zip") as archive:
                self.assertEqual(archive.read("Mute-Windows-x64/Mute.exe"), built.read_bytes())


if __name__ == "__main__":
    unittest.main()
