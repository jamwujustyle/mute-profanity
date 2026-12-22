"""The release installer, run against a local server and a throwaway home folder.

The archive it downloads here is a stand-in whose programs only record how
they were called, so nothing is installed and no desktop setting is touched.
"""

import functools
import hashlib
import http.server
import io
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import threading
import unittest

SCRIPT = Path(__file__).resolve().parents[1] / "install.sh"
PYTHON = "/usr/bin/python3"
TOOLS = ("sh", "awk", "sha256sum", "mktemp", "rm", "uname", "id", "cat", "tar", "gzip", "mkdir", "sed")
MACHINES = {"x86_64": "x86_64", "amd64": "x86_64", "aarch64": "aarch64", "arm64": "aarch64"}
ARCHIVE = f"Mute-Linux-{MACHINES.get(os.uname().machine if hasattr(os, 'uname') else '', 'x86_64')}.tar.gz"
COMMAND = '''#!/bin/sh
if [ "${1:-}" = "--version" ]; then
    [ "${MUTE_TEST_BROKEN:-}" = command ] && { echo "profanity: error while loading shared libraries: libibus-1.0.so.5" >&2; exit 127; }
    echo "Mute 9.9.9"
    exit 0
fi
printf '%s\\n' "$*" >> "$MUTE_TEST_LOG"
[ "${MUTE_TEST_FAIL:-}" = "${1:-}" ] && exit 7
exit 0
'''
WINDOW = '''#!/bin/sh
[ "${MUTE_TEST_BROKEN:-}" = window ] && { echo "mute-settings: error while loading shared libraries: libgtk-3.so.0" >&2; exit 127; }
exit 0
'''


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
        self.cache = self.root / "cache"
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

    def publish(self, where: str, *, checksum: str | None = None, layout: str = "Mute-Linux/bin") -> None:
        target = self.root / "served" / where
        target.mkdir(parents=True)
        lines = [f"{'0' * 64}  Mute-Windows-x64.zip"]
        for name in sorted({ARCHIVE, "Mute-Linux-x86_64.tar.gz", "Mute-Linux-aarch64.tar.gz"}):
            with tarfile.open(target / name, "w:gz") as archive:
                for program, text in (("profanity", COMMAND), ("mute-settings", WINDOW)):
                    info = tarfile.TarInfo(f"{layout}/{program}")
                    info.mode, info.size = 0o755, len(text.encode())
                    archive.addfile(info, io.BytesIO(text.encode()))
            digest = hashlib.sha256((target / name).read_bytes()).hexdigest()
            lines.append(f"{checksum or digest}  {name}")
        (target / "SHA256SUMS").write_text("\n".join(lines) + "\n", encoding="utf-8")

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
                       "XDG_CACHE_HOME": str(self.cache),
                       "MUTE_DOWNLOAD_BASE": f"http://127.0.0.1:{self.server.server_address[1]}/",
                       "XDG_CURRENT_DESKTOP": "ubuntu:GNOME", "PATH": path or os.environ["PATH"], **extra}
        command = ["sh", "-s", "--", *arguments] if piped else ["sh", str(SCRIPT), *arguments]
        return subprocess.run(command, input=SCRIPT.read_text(encoding="utf-8") if piped else None,
                              env=environment, capture_output=True, text=True, timeout=60)

    def calls(self) -> list[str]:
        return self.log.read_text(encoding="utf-8").splitlines() if self.log.exists() else []

    def leftovers(self) -> list[Path]:
        """Whatever the script left in its work folders."""
        return [*self.scratch.iterdir(), *(self.cache.iterdir() if self.cache.exists() else ())]

    def test_installs_the_verified_download_and_leaves_the_filter_off(self):
        result = self.install()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.calls(), ["install"])
        self.assertIn("Mute 9.9.9 is installed. It is not filtering yet.", result.stdout)
        self.assertIn("profanity on", result.stdout)
        self.assertNotIn("An earlier version", result.stdout)
        self.assertEqual(self.leftovers(), [], "The download was not cleaned up")
        self.assertEqual(QuietHandler.requests, ["/latest/download/SHA256SUMS", f"/latest/download/{ARCHIVE}"])

    def test_enable_follows_a_successful_install_and_a_replaced_version_is_mentioned(self):
        for earlier in ("run.py", "bin/profanity"):
            with self.subTest(earlier=earlier):
                self.log.unlink(missing_ok=True)
                installed = self.home / ".local/share/mute-profanity" / earlier
                installed.parent.mkdir(parents=True, exist_ok=True)
                installed.write_text("", encoding="utf-8")
                result = self.install("--enable")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(self.calls(), ["install", "on"])
                self.assertIn("Mute 9.9.9 is installed and turned on.", result.stdout)
                self.assertIn("An earlier version was replaced.", result.stdout)
                installed.unlink()

    def test_failed_install_is_reported_and_nothing_is_enabled(self):
        result = self.install("--enable", MUTE_TEST_FAIL="install")
        self.assertEqual(result.returncode, 1)
        self.assertEqual(self.calls(), ["install"])
        self.assertIn("installation did not finish", result.stderr)
        self.assertNotIn("is installed", result.stdout)
        self.assertEqual(self.leftovers(), [])
        self.log.unlink()
        result = self.install("--enable", MUTE_TEST_FAIL="on")
        self.assertEqual(result.returncode, 1)
        self.assertEqual(self.calls(), ["install", "on"])
        self.assertIn("is installed, but the filter could not be turned on", result.stderr)

    def test_programs_that_cannot_start_install_nothing_and_name_what_is_missing(self):
        for broken, library in (("command", "libibus-1.0.so.5"), ("window", "libgtk-3.so.0")):
            with self.subTest(broken=broken):
                result = self.install("--enable", MUTE_TEST_BROKEN=broken)
                self.assertEqual(result.returncode, 1)
                self.assertIn("the programs do not start on this system; nothing was installed.", result.stderr)
                self.assertIn(library, result.stderr)
                self.assertIn("sudo apt install libgtk-3-0 libibus-1.0-5 ibus", result.stderr)
                self.assertEqual(self.calls(), [])
                self.assertEqual(self.leftovers(), [])
                result = self.install("--dry-run", MUTE_TEST_BROKEN=broken)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn("a real install would stop here", result.stdout)
                self.assertIn(library, result.stdout)
                self.assertIn("Verified the download. Dry run: nothing was installed.", result.stdout)
                self.assertEqual(self.calls(), [])

    def test_wrong_checksum_installs_nothing(self):
        shutil.rmtree(self.root / "served")
        self.publish("latest/download", checksum="1" * 64)
        result = self.install("--dry-run")
        self.assertEqual(result.returncode, 1)
        self.assertIn("does not match its checksum; nothing was installed", result.stderr)
        self.assertEqual(self.calls(), [])
        self.assertNotIn("Verified", result.stdout)
        (self.root / "served/latest/download/SHA256SUMS").write_text("", encoding="utf-8")
        self.assertIn(f"does not list {ARCHIVE}", self.install("--dry-run").stderr)

    def test_an_archive_with_another_layout_installs_nothing(self):
        shutil.rmtree(self.root / "served")
        self.publish("latest/download", layout="Elsewhere/bin")
        result = self.install()
        self.assertEqual(result.returncode, 1)
        self.assertIn("has an unexpected layout; nothing was installed", result.stderr)
        self.assertEqual(self.calls(), [])
        self.assertEqual(self.leftovers(), [])

    def test_dry_run_verifies_and_installs_nothing(self):
        for piped in (False, True):
            with self.subTest(piped=piped):
                result = self.install("--dry-run", "--enable", piped=piped)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn("Verified Mute 9.9.9. Dry run: nothing was installed.", result.stdout)
                self.assertIn("Would run: profanity install", result.stdout)
                self.assertIn("Would run: profanity on", result.stdout)
                self.assertEqual(self.calls(), [])
                self.assertEqual(self.leftovers(), [])
                self.assertEqual(list(self.home.iterdir()), [])

    def test_the_download_is_unpacked_in_the_cache_folder_of_the_user(self):
        # Without the variable, or with a relative one, that is ~/.cache.
        for value in ("", "relative/cache"):
            with self.subTest(value=value):
                result = self.install("--dry-run", XDG_CACHE_HOME=value)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual([path.name for path in self.home.iterdir()], [".cache"])
                self.assertEqual(list((self.home / ".cache").iterdir()), [])
                self.assertEqual(self.leftovers(), [])

    def test_named_release_is_fetched_from_its_own_tag_and_a_missing_one_fails(self):
        self.publish("download/v9.9.9")
        QuietHandler.requests = []
        for arguments in (("--version", "v9.9.9"), ("--version=v9.9.9",)):
            with self.subTest(arguments=arguments):
                self.assertEqual(self.install("--dry-run", *arguments).returncode, 0)
        self.assertEqual(set(QuietHandler.requests),
                         {"/download/v9.9.9/SHA256SUMS", f"/download/v9.9.9/{ARCHIVE}"})
        result = self.install("--dry-run", "--version", "v0.0.1")
        self.assertEqual(result.returncode, 1)
        self.assertIn("Is v0.0.1 a published release?", result.stderr)

    def test_a_release_without_a_download_for_this_script_says_so(self):
        (self.root / "served/latest/download" / ARCHIVE).unlink()
        result = self.install()
        self.assertEqual(result.returncode, 1)
        self.assertIn(f"could not download {ARCHIVE}", result.stderr)
        self.assertIn("before v0.4.0", result.stderr)
        self.assertEqual(self.leftovers(), [])

    def machine(self, name: str) -> str:
        """A PATH on which `uname -m` reports another processor."""
        directory = self.root / f"machine-{name}"
        directory.mkdir(exist_ok=True)
        (directory / "uname").write_text(
            f'#!/bin/sh\n[ "${{1:-}}" = "-m" ] && {{ echo {name}; exit 0; }}\nexec {shutil.which("uname")} "$@"\n')
        (directory / "uname").chmod(0o755)
        return f"{directory}:{os.environ['PATH']}"

    def test_the_download_follows_the_processor_and_an_unknown_one_is_refused(self):
        for name, archive in (("x86_64", "Mute-Linux-x86_64.tar.gz"), ("aarch64", "Mute-Linux-aarch64.tar.gz"),
                              ("arm64", "Mute-Linux-aarch64.tar.gz")):
            with self.subTest(name=name):
                QuietHandler.requests = []
                result = self.install("--dry-run", path=self.machine(name))
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(QuietHandler.requests[-1], f"/latest/download/{archive}")
        QuietHandler.requests = []
        result = self.install(path=self.machine("riscv64"))
        self.assertEqual(result.returncode, 1)
        self.assertIn("there is no download for this processor (riscv64)", result.stderr)
        self.assertIn("BUILDING.md", result.stderr)
        self.assertEqual(QuietHandler.requests, [])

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
                 (("--version", "0.4.0"), {}, "looks like v0.4.0"),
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
