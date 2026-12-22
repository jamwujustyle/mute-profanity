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
windows_spec = importlib.util.spec_from_file_location("build_windows", ROOT / "tools/build-windows.py")
build_windows = importlib.util.module_from_spec(windows_spec)
windows_spec.loader.exec_module(build_windows)


def program(machine=62, *, little=True) -> bytes:
    """The start of a compiled program for one processor; enough for the packager to read."""
    order = "<" if little else ">"
    return b"\x7fELF\x02" + (b"\x01" if little else b"\x02") + b"\x01" + bytes(9) + struct.pack(order + "HH", 2, machine) \
        + b"synthetic program"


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

    def test_windows_archive_contains_only_executable_and_delivery_files(self):
        with tempfile.TemporaryDirectory(prefix="Mute Windows package ") as directory:
            root = Path(directory)
            source, output = root / "source", root / "output"
            source.mkdir()
            output.mkdir()
            for name in ("README.md", "LICENSE", "start-windows.cmd", "VERIFICATION.md",
                         "private-key.txt", "run.py"):
                (source / name).write_text(name, encoding="utf-8")
            # Only package selection is exercised here; this is not a runnable executable.
            fixture = b"MZ synthetic packaging test fixture\x00"
            (output / "Mute.exe").write_bytes(fixture)
            archive_path = build_windows.package(source, output)
            for include_building in (False, True):
                if include_building:
                    (source / "BUILDING.md").write_text("Build instructions", encoding="utf-8")
                    archive_path = build_windows.package(source, output)
                with zipfile.ZipFile(archive_path) as archive:
                    expected = {"Mute.exe", "README.md", "LICENSE", "start-windows.cmd"}
                    if include_building:
                        expected.add("BUILDING.md")
                    self.assertEqual(set(archive.namelist()),
                                     {f"Mute-Windows-x64/{name}" for name in expected})
                    self.assertIsNone(archive.testzip())
                    self.assertEqual(archive.read("Mute-Windows-x64/Mute.exe"), fixture)
                for path in (output / "Mute.exe", archive_path):
                    self.assertEqual(path.with_name(path.name + ".sha256").read_text(),
                                     f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.name}\n")

    def test_windows_packager_rejects_missing_or_non_windows_output(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            with self.assertRaises(RuntimeError):
                build_windows.package(root, root)
            (root / "Mute.exe").write_bytes(b"not a Windows executable")
            with self.assertRaises(RuntimeError):
                build_windows.package(root, root)

    @unittest.skipUnless(Path("/usr/bin/python3").is_file() and os.name == "posix", "Linux launcher")
    def test_linux_launcher_handles_spaces_and_stops_after_install_failure(self):
        with tempfile.TemporaryDirectory(prefix="Mute's app ") as directory:
            root = Path(directory)
            launcher = root / "install-linux.sh"
            launcher.write_bytes((ROOT / "install-linux.sh").read_bytes())
            (root / "run.py").write_text(
                "import os, pathlib, sys\n"
                "with pathlib.Path(os.environ['MUTE_TEST_LOG']).open('a') as f:\n"
                "    f.write(sys.argv[1] + '\\n')\n"
                "raise SystemExit(int(os.environ.get('MUTE_TEST_EXIT', '0')))\n", encoding="utf-8")
            log = root / "calls.txt"
            env = dict(os.environ, MUTE_TEST_LOG=str(log))
            result = subprocess.run(["/bin/sh", str(launcher)], cwd="/", env=env, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(log.read_text(), "install\nenable\n")
            log.unlink()
            env["MUTE_TEST_EXIT"] = "7"
            result = subprocess.run(["/bin/sh", str(launcher)], cwd="/", env=env, capture_output=True)
            self.assertEqual(result.returncode, 7)
            self.assertEqual(log.read_text(), "install\n")


if __name__ == "__main__":
    unittest.main()
