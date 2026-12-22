"""The release installer, run against a local server and a throwaway home folder.

The archive it downloads here is a stand-in whose ``run.py`` only records how
it was called, so nothing is installed and no desktop setting is touched.
"""

import functools
import hashlib
import http.server
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest
import zipfile

SCRIPT = Path(__file__).resolve().parents[1] / "install.sh"
PYTHON = "/usr/bin/python3"
TOOLS = ("sh", "awk", "sha256sum", "mktemp", "rm", "uname", "id", "cat")
STAND_IN = '''import os, sys
if sys.argv[1:] == ["--version"]:
    print("Mute 9.9.9")
    raise SystemExit(0)
with open(os.environ["MUTE_TEST_LOG"], "a", encoding="utf-8") as log:
    log.write(" ".join(sys.argv[1:]) + "\\n")
raise SystemExit(7 if os.environ.get("MUTE_TEST_FAIL") == sys.argv[1] else 0)
'''


def system_libraries() -> bool:
    check = ("import gi; gi.require_version('IBus', '1.0'); gi.require_version('Gtk', '3.0'); "
             "from gi.repository import IBus, Gtk")
    return subprocess.run([PYTHON, "-c", check], capture_output=True).returncode == 0


class QuietHandler(http.server.SimpleHTTPRequestHandler):
    requests: list[str] = []

    def log_message(self, *_arguments):
        pass

    def do_GET(self):
        self.requests.append(self.path)
        super().do_GET()


@unittest.skipUnless(sys.platform.startswith("linux") and Path(PYTHON).exists()
                     and all(shutil.which(tool) for tool in TOOLS), "Needs a Linux shell and the system Python")
class ReleaseInstallerTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="mute-web-install-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.home = self.root / "home"
        self.scratch = self.root / "tmp"
        self.log = self.root / "calls.log"
        for directory in (self.home, self.scratch):
            directory.mkdir()
        self.publish("latest/download")
        QuietHandler.requests = []
        handler = functools.partial(QuietHandler, directory=str(self.root / "served"))
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
        thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(thread.join, 5)
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)

    def publish(self, where: str, *, checksum: str | None = None) -> None:
        target = self.root / "served" / where
        target.mkdir(parents=True)
        with zipfile.ZipFile(target / "Mute-Linux.zip", "w") as archive:
            archive.writestr("Mute-Linux/run.py", STAND_IN)
        digest = hashlib.sha256((target / "Mute-Linux.zip").read_bytes()).hexdigest()
        (target / "SHA256SUMS").write_text(
            f"{'0' * 64}  Mute-Windows-x64.zip\n{checksum or digest}  Mute-Linux.zip\n", encoding="utf-8")

    def tools(self, *downloaders: str) -> str:
        """A PATH that holds only what the script needs, plus the chosen downloaders."""
        directory = self.root / ("bin-" + "-".join(downloaders or ("none",)))
        directory.mkdir(exist_ok=True)
        for tool in (*TOOLS, *downloaders):
            link = directory / tool
            if not link.exists():
                link.symlink_to(shutil.which(tool))
        return str(directory)

    def install(self, *arguments, path=None, piped=False, **extra):
        environment = {"HOME": str(self.home), "TMPDIR": str(self.scratch), "MUTE_TEST_LOG": str(self.log),
                       "MUTE_DOWNLOAD_BASE": f"http://127.0.0.1:{self.server.server_address[1]}/",
                       "XDG_CURRENT_DESKTOP": "ubuntu:GNOME", "PATH": path or os.environ["PATH"], **extra}
        command = ["sh", "-s", "--", *arguments] if piped else ["sh", str(SCRIPT), *arguments]
        return subprocess.run(command, input=SCRIPT.read_text(encoding="utf-8") if piped else None,
                              env=environment, capture_output=True, text=True, timeout=60)

    def calls(self) -> list[str]:
        return self.log.read_text(encoding="utf-8").splitlines() if self.log.exists() else []

    @unittest.skipUnless(system_libraries(), "Needs the system GTK and IBus bindings")
    def test_installs_the_verified_download_and_leaves_the_filter_off(self):
        result = self.install()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.calls(), ["install"])
        self.assertIn("Mute 9.9.9 is installed. It is not filtering yet.", result.stdout)
        self.assertIn("profanity on", result.stdout)
        self.assertNotIn("An earlier version", result.stdout)
        self.assertEqual(list(self.scratch.iterdir()), [], "The download was not cleaned up")
        self.assertEqual(QuietHandler.requests, ["/latest/download/SHA256SUMS", "/latest/download/Mute-Linux.zip"])

    @unittest.skipUnless(system_libraries(), "Needs the system GTK and IBus bindings")
    def test_enable_follows_a_successful_install_and_a_replaced_version_is_mentioned(self):
        installed = self.home / ".local/share/mute-profanity/run.py"
        installed.parent.mkdir(parents=True)
        installed.write_text("", encoding="utf-8")
        result = self.install("--enable")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.calls(), ["install", "enable"])
        self.assertIn("Mute 9.9.9 is installed and turned on.", result.stdout)
        self.assertIn("An earlier version was replaced.", result.stdout)

    @unittest.skipUnless(system_libraries(), "Needs the system GTK and IBus bindings")
    def test_failed_install_is_reported_and_nothing_is_enabled(self):
        result = self.install("--enable", MUTE_TEST_FAIL="install")
        self.assertEqual(result.returncode, 1)
        self.assertEqual(self.calls(), ["install"])
        self.assertIn("installation did not finish", result.stderr)
        self.assertNotIn("is installed", result.stdout)
        self.assertEqual(list(self.scratch.iterdir()), [])

    def test_wrong_checksum_installs_nothing(self):
        shutil.rmtree(self.root / "served")
        self.publish("latest/download", checksum="1" * 64)
        result = self.install("--dry-run")
        self.assertEqual(result.returncode, 1)
        self.assertIn("does not match its checksum; nothing was installed", result.stderr)
        self.assertEqual(self.calls(), [])
        self.assertNotIn("Verified", result.stdout)
        (self.root / "served/latest/download/SHA256SUMS").write_text("", encoding="utf-8")
        self.assertIn("does not list Mute-Linux.zip", self.install("--dry-run").stderr)

    def test_dry_run_verifies_and_installs_nothing(self):
        for piped in (False, True):
            with self.subTest(piped=piped):
                result = self.install("--dry-run", "--enable", piped=piped)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn("Verified Mute 9.9.9. Dry run: nothing was installed.", result.stdout)
                self.assertIn("Would run: /usr/bin/python3 run.py install", result.stdout)
                self.assertIn("Would run: /usr/bin/python3 run.py enable", result.stdout)
                self.assertEqual(self.calls(), [])
                self.assertEqual(list(self.scratch.iterdir()), [])
                self.assertFalse((self.home / ".local").exists())

    def test_named_release_is_fetched_from_its_own_tag_and_a_missing_one_fails(self):
        self.publish("download/v9.9.9")
        QuietHandler.requests = []
        for arguments in (("--version", "v9.9.9"), ("--version=v9.9.9",)):
            with self.subTest(arguments=arguments):
                self.assertEqual(self.install("--dry-run", *arguments).returncode, 0)
        self.assertEqual(set(QuietHandler.requests),
                         {"/download/v9.9.9/SHA256SUMS", "/download/v9.9.9/Mute-Linux.zip"})
        result = self.install("--dry-run", "--version", "v0.0.1")
        self.assertEqual(result.returncode, 1)
        self.assertIn("Is v0.0.1 a published release?", result.stderr)

    def test_every_downloader_works_including_python_alone(self):
        available = [tool for tool in ("curl", "wget") if shutil.which(tool)]
        for downloaders in ([tool] for tool in available) if available else ():
            with self.subTest(downloaders=downloaders):
                result = self.install("--dry-run", path=self.tools(*downloaders))
                self.assertEqual(result.returncode, 0, result.stderr)
        result = self.install("--dry-run", path=self.tools())
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Verified Mute 9.9.9", result.stdout)

    def test_bad_arguments_stop_before_any_download(self):
        cases = ((("--bogus",), {}, "unknown option"),
                 (("--version",), {}, "needs a release tag"),
                 (("--version", "0.3.0"), {}, "looks like v0.3.0"),
                 (("--version", "v1;id"), {}, "not a release tag"),
                 (("--version", "v1/../x"), {}, "not a release tag"),
                 ((), {"MUTE_REPOSITORY": "one/two/three"}, "not a GitHub repository"),
                 ((), {"MUTE_REPOSITORY": "name only"}, "not a GitHub repository"))
        for arguments, environment, message in cases:
            with self.subTest(arguments=arguments, environment=environment):
                result = self.install(*arguments, **environment)
                self.assertEqual(result.returncode, 1)
                self.assertIn(message, result.stderr)
        self.assertEqual(QuietHandler.requests, [])
        self.assertEqual(self.calls(), [])
        help_text = self.install("--help")
        self.assertEqual(help_text.returncode, 0)
        self.assertIn("--dry-run", help_text.stdout)

    def test_other_desktops_get_a_note_instead_of_a_refusal(self):
        result = self.install("--dry-run", XDG_CURRENT_DESKTOP="KDE")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("made for Ubuntu GNOME 46 to 50; this desktop reports 'KDE'", result.stdout)


if __name__ == "__main__":
    unittest.main()
