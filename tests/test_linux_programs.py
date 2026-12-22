"""The C programs as they are delivered; run with ``tools/test-linux.sh``.

Each check installs the staged app into a home folder of its own and runs the
real commands there. GNOME's input sources live in a settings file inside that
folder, IBus is a private daemon started by a stand-in for systemd, and the
session bus belongs to the runner. Nothing here reads or changes the desktop
the checks run on; they refuse to start outside the runner's folder.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import re
import shlex
import shutil
import signal
import stat
import subprocess
import sys
import time
import unittest
import xml.etree.ElementTree as ElementTree

ROOT = os.environ.get("MUTE_LINUX_TEST_ROOT", "")
STAGE = Path(os.environ.get("MUTE_STAGE", ""))
SOURCE = Path(__file__).resolve().parent.parent
VERSION = re.search(r'MUTE_VERSION "([^"]+)"', (SOURCE / "src/core/version.h").read_text()).group(1)
SERVICE = "org.freedesktop.IBus.session.GNOME.service"
SOURCES = "org.gnome.desktop.input-sources"
UUID = "mute-profanity@local"

# Stands in for systemd. "restart" starts a private IBus daemon the way the
# real service would: with the component path that the installed drop-in sets.
SYSTEMCTL = r'''#!/usr/bin/python3
import os, re, signal, subprocess, sys, time
from pathlib import Path

folder = Path(os.environ["MUTE_TEST_FOLDER"])
with (folder / "systemctl.log").open("a") as log:
    log.write(" ".join(sys.argv[1:]) + "\n")
mode = (folder / "systemctl.mode").read_text().strip() if (folder / "systemctl.mode").exists() else "start"
if sys.argv[1:] == ["--user", "daemon-reload"]:
    sys.exit(1 if mode == "no-bus" else 0)
if sys.argv[1:] != ["--user", "restart", "%s"]:
    sys.exit(64)
if mode in ("fail", "no-bus"):
    sys.exit(1)
if mode == "hang":
    time.sleep(60)
if mode == "idle":
    sys.exit(0)
dropin = Path(os.environ["MUTE_TEST_CONFIG"]) / "systemd/user/%s.d/60-mute-profanity.conf"
value = re.search(r'^Environment="(.*)"$', dropin.read_text(encoding="utf-8"), re.M).group(1)
value = re.sub(r'\\(.)', r'\1', value).replace("%%%%", "%%")
name, _, paths = value.partition("=")
if name != "IBUS_COMPONENT_PATH" or not paths.endswith(":/usr/share/ibus/component"):
    sys.exit(65)
record = folder / "ibus.pid"
if record.exists():
    # A restart ends the previous daemon; only one this folder started is ever signalled.
    previous = record.read_text().strip()
    record.unlink()
    try:
        ours = str(folder).encode() in Path("/proc", previous, "cmdline").read_bytes()
    except OSError:
        ours = False
    if ours:
        os.kill(int(previous), signal.SIGKILL)
# Only the app's own engines: the private daemon never loads system ones.
environment = dict(os.environ, IBUS_COMPONENT_PATH=paths[:-len(":/usr/share/ibus/component")])
# The daemon ends when the program that started it does, and this stand-in
# returns at once as systemctl does. A shell stays behind as its parent.
keeper = 'ibus-daemon "$@" & echo $! > "$MUTE_TEST_FOLDER/ibus.pid"; wait'
with (folder / "ibus.log").open("ab") as log:
    subprocess.Popen(["/bin/sh", "-c", keeper, "sh", "--single", "--panel", "disable", "--emoji-extension", "disable",
                      "--config", "disable", "--cache", "none", "--timeout", "3000",
                      "--address", os.environ["IBUS_ADDRESS"]],
                     env=environment, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                     start_new_session=True)
deadline = time.monotonic() + 5
while not record.exists() and time.monotonic() < deadline:
    time.sleep(0.01)
''' % (SERVICE, SERVICE)

# Select an engine in the private daemon and type words through a real input
# context. Prints which keys the engine kept from the application.
TYPIST = r'''
import json, sys, time
import gi
gi.require_version("IBus", "1.0")
from gi.repository import GLib, IBus

IBus.init()
bus = IBus.Bus.new()
if not bus.is_connected():
    raise SystemExit("the private IBus daemon is not running")
context = GLib.MainContext.default()

def pump(seconds):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        while context.pending():
            context.iteration(False)
        time.sleep(0.002)

client = bus.create_input_context("mute-check")
client.set_capabilities(int(IBus.Capabilite.PREEDIT_TEXT | IBus.Capabilite.FOCUS))
client.focus_in()
bus.set_global_engine(sys.argv[1])
deadline = time.monotonic() + 10
while not bus.name_has_owner("org.freedesktop.IBus.MuteProfanity"):
    if time.monotonic() > deadline:
        raise SystemExit("the installed engine did not start")
    pump(0.02)
pump(0.3)
kept = {}
for word in sys.argv[2:]:
    kept[word] = [bool(client.process_key_event(IBus.unicode_to_keyval(character), 0, 0)) for character in word]
    client.process_key_event(IBus.KEY_space, 0, 0)
    pump(0.05)
selected = bus.get_global_engine()
print(json.dumps({"engine": selected.get_name() if selected else None, "kept": kept}))
'''


@unittest.skipUnless(ROOT and STAGE.name, "Run tools/test-linux.sh for the isolated checks of the C programs")
class LinuxPrograms(unittest.TestCase):
    home_name = "home"
    serial = 0

    @classmethod
    def setUpClass(cls):
        root = Path(ROOT)
        # Refuse to run anywhere but in the runner's private folder.
        if root.parent != Path("/tmp") or not root.name.startswith("mute-linux-test."):
            raise RuntimeError("these checks run only inside the folder of tools/test-linux.sh")
        if Path(os.environ.get("HOME", "/")).parent != root or os.environ.get("GSETTINGS_BACKEND") != "keyfile":
            raise RuntimeError("these checks need the private home folder and settings file of tools/test-linux.sh")
        for name in ("DISPLAY", "WAYLAND_DISPLAY", "XDG_CONFIG_HOME", "XDG_DATA_HOME"):
            if name in os.environ:
                raise RuntimeError(f"{name} must not be inherited by these checks")
        if "/run/user/" in os.environ.get("DBUS_SESSION_BUS_ADDRESS", "/run/user/"):
            raise RuntimeError("these checks need the private session bus of tools/test-linux.sh")

    def setUp(self):
        type(self).serial += 1
        self.folder = Path(ROOT) / f"check-{self.serial}"
        self.home = self.folder / self.home_name
        self.config = self.home / ".config"
        self.data = self.home / ".local/share"
        self.app = self.data / "mute-profanity"
        self.command = self.home / ".local/bin/profanity"
        fake = self.folder / "fakebin"
        for folder in (self.home, fake, self.folder / "runtime"):
            folder.mkdir(parents=True)
        (self.folder / "runtime").chmod(0o700)
        (fake / "systemctl").write_text(SYSTEMCTL, encoding="utf-8")
        (fake / "systemctl").chmod(0o755)
        self.environment = {**os.environ, "HOME": str(self.home), "XDG_RUNTIME_DIR": str(self.folder / "runtime"),
                            "IBUS_ADDRESS": f"unix:path={self.folder}/ibus.sock",
                            "PATH": f"{fake}:{os.environ['PATH']}", "MUTE_TEST_FOLDER": str(self.folder),
                            "MUTE_TEST_CONFIG": str(self.config)}

    def tearDown(self):
        # End the private daemon of this check, and only a process that is one:
        # its command line names this check's folder.
        record = self.folder / "ibus.pid"
        if record.exists():
            daemon = record.read_text().strip()
            record.unlink()
            try:
                ours = str(self.folder).encode() in Path("/proc", daemon, "cmdline").read_bytes()
            except OSError:
                ours = False
            if ours:
                os.kill(int(daemon), signal.SIGKILL)

    # ---- helpers ----

    def run_program(self, program, *arguments, timeout=30, **variables):
        return subprocess.run([str(program), *map(str, arguments)], env={**self.environment, **variables},
                              capture_output=True, text=True, timeout=timeout, stdin=subprocess.DEVNULL)

    def staged(self, *arguments, **variables):
        return self.run_program(STAGE / "bin/profanity", *arguments, **variables)

    def installed(self, *arguments, **variables):
        return self.run_program(self.app / "bin/profanity", *arguments, **variables)

    def install(self):
        result = self.staged("install")
        self.assertEqual(result.returncode, 0, result.stderr)
        return result

    def mode(self, value):
        (self.folder / "systemctl.mode").write_text(value)

    def systemd_calls(self):
        log = self.folder / "systemctl.log"
        return log.read_text().splitlines() if log.exists() else []

    def setting(self, schema, key, value=None):
        command = ["gsettings", "get" if value is None else "set", schema, key]
        result = subprocess.run(command + ([] if value is None else [value]), env=self.environment,
                                capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout.strip().removeprefix("@a(ss) ").removeprefix("@as ")

    def sources(self, key="sources", value=None):
        return self.setting(SOURCES, key, value)

    def saved(self):
        return json.loads((self.config / "mute-profanity/config.json").read_text(encoding="utf-8"))

    def type_words(self, engine, *words):
        result = subprocess.run(["/usr/bin/python3", "-c", TYPIST, engine, *words], env=self.environment,
                                capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stderr)
        return json.loads(result.stdout)

    def engine_programs(self):
        """The running programs that were started from this check's home folder."""
        found = []
        for entry in Path("/proc").iterdir():
            if entry.name.isdigit():
                try:
                    program = os.readlink(entry / "exe")
                except OSError:
                    continue
                if program.startswith(str(self.folder)):
                    found.append(program)
        return found

    def tree(self):
        return sorted(str(path.relative_to(self.home)) for path in self.home.rglob("*") if not path.is_dir())

    # ---- installing ----

    def test_install_stages_the_whole_app_and_switches_nothing_on(self):
        result = self.install()
        self.assertIn("profanity on", result.stdout)
        self.assertNotIn("session bus is unavailable", result.stdout)
        for program in ("profanity", "mute-engine", "mute-settings"):
            self.assertTrue(os.access(self.app / "bin" / program, os.X_OK), program)
        self.assertEqual((self.app / "bin/mute-engine").read_bytes(), (STAGE / "bin/mute-engine").read_bytes())
        self.assertEqual(self.tree(), sorted([
            ".config/systemd/user/" + SERVICE + ".d/60-mute-profanity.conf",
            ".local/bin/profanity",
            ".local/share/applications/mute-profanity.desktop",
            ".local/share/gnome-shell/extensions/" + UUID + "/bridge.json",
            ".local/share/gnome-shell/extensions/" + UUID + "/extension.js",
            ".local/share/gnome-shell/extensions/" + UUID + "/metadata.json",
            ".local/share/icons/hicolor/scalable/apps/mute-profanity.svg",
            ".local/share/mute-profanity/LICENSE",
            ".local/share/mute-profanity/README.md",
            ".local/share/mute-profanity/assets/gnome-extension/extension.js",
            ".local/share/mute-profanity/assets/gnome-extension/metadata.json",
            ".local/share/mute-profanity/assets/mute-profanity.svg",
            ".local/share/mute-profanity/bin/mute-engine",
            ".local/share/mute-profanity/bin/mute-settings",
            ".local/share/mute-profanity/bin/profanity",
            ".local/share/mute-profanity/ibus/mute-profanity.xml",
        ]))
        self.assertTrue((self.config / "mute-profanity/wordlists").is_dir())
        # Neither the saved preferences nor GNOME's input sources were touched.
        self.assertFalse((self.config / "mute-profanity/config.json").exists())
        self.assertFalse((self.config / "glib-2.0").exists())
        self.assertEqual(self.systemd_calls(), ["--user daemon-reload"])
        self.assertEqual(self.engine_programs(), [])

    def test_installed_files_name_the_installed_programs(self):
        self.install()
        component = ElementTree.parse(self.app / "ibus/mute-profanity.xml").getroot()
        self.assertEqual(component.findtext("name"), "org.freedesktop.IBus.MuteProfanity")
        self.assertEqual(component.findtext("version"), VERSION)
        self.assertEqual(shlex.split(component.findtext("exec")), [str(self.app / "bin/mute-engine")])
        engines = component.findall("engines/engine")
        self.assertEqual([(engine.findtext("name"), engine.findtext("language"), engine.findtext("layout"))
                          for engine in engines], [("mute-en", "en", "us"), ("mute-ru", "ru", "ru")])
        for engine in engines:
            self.assertEqual(engine.findtext("icon"), str(self.data / "icons/hicolor/scalable/apps/mute-profanity.svg"))
        dropin = (self.config / "systemd/user" / (SERVICE + ".d") / "60-mute-profanity.conf").read_text()
        escaped = str(self.app).replace("\\", "\\\\").replace('"', '\\"').replace("%", "%%")
        self.assertIn(f'Environment="IBUS_COMPONENT_PATH={escaped}/ibus:/usr/share/ibus/component"\n', dropin)
        self.assertIn("ExecStart=\nExecStart=/bin/sh -c 'exec /usr/bin/ibus-daemon --cache none --panel disable ", dropin)
        desktop = (self.data / "applications/mute-profanity.desktop").read_text()
        # The desktop-entry rules: quoted, with " ` $ \\ escaped and a literal % doubled.
        quoted = re.sub(r'(["`$\\])', r"\\\1", str(self.app)).replace("%", "%%")
        self.assertIn(f'Exec="{quoted}/bin/mute-settings"\n', desktop)
        self.assertIn("Icon=mute-profanity\n", desktop)
        bridge = self.data / "gnome-shell/extensions" / UUID / "bridge.json"
        self.assertEqual(json.loads(bridge.read_text()), {"entry_path": str(self.app / "bin/profanity")})
        self.assertEqual(stat.S_IMODE(bridge.stat().st_mode), 0o600)
        self.assertEqual((bridge.parent / "extension.js").read_bytes(),
                         (SOURCE / "assets/gnome-extension/extension.js").read_bytes())

    def test_the_profanity_command_reaches_the_installed_program(self):
        self.install()
        self.assertEqual(stat.S_IMODE(self.command.stat().st_mode), 0o755)
        self.assertIn("# Managed by Mute: profanity command", self.command.read_text())
        self.assertEqual(self.run_program(self.command, "--version").stdout, f"Mute {VERSION}\n")
        self.assertEqual(self.run_program(self.command, "check", "what the", "hell").stdout, "Allowed.\n")
        self.assertEqual(self.run_program(self.command, "off").returncode, 0)
        self.assertEqual(self.run_program(self.command).stdout, "Profanity filter: off\n")

    def test_installed_copy_can_install_itself_again(self):
        self.install()
        before = self.tree()
        result = self.installed("install")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.tree(), before)
        self.assertEqual(self.installed("--version").stdout, f"Mute {VERSION}\n")

    def test_install_replaces_the_python_version_and_keeps_settings_and_dictionaries(self):
        (self.app / "mute_profanity").mkdir(parents=True)
        for name in ("run.py", "mute_profanity/core.py", "install-linux.sh", "BUILDING.md", "VERIFICATION.md"):
            (self.app / name).write_text("old\n")
        self.command.parent.mkdir(parents=True)
        self.command.write_text("#!/bin/sh\n# Managed by Mute: profanity command\nexec /usr/bin/python3 run.py \"$@\"\n")
        lists = self.config / "mute-profanity/wordlists"
        lists.mkdir(parents=True)
        (lists / "mine.txt").write_text("zorglub\n")
        (lists.parent / "config.json").write_text('{"enabled": false, "cooldown_seconds": 21}\n')
        self.install()
        for name in ("run.py", "mute_profanity", "install-linux.sh", "BUILDING.md", "VERIFICATION.md"):
            self.assertFalse((self.app / name).exists(), name)
        self.assertEqual(self.run_program(self.command, "--version").stdout, f"Mute {VERSION}\n")
        self.assertEqual((lists / "mine.txt").read_text(), "zorglub\n")
        self.assertEqual(self.saved(), {"enabled": False, "cooldown_seconds": 21})
        self.assertEqual(self.installed("check", "zorglub").stdout, "Blocked when the word ends (dictionary mine.txt).\n")

    def test_install_preserves_an_unrelated_existing_command(self):
        self.command.parent.mkdir(parents=True)
        self.command.write_text("#!/bin/sh\necho mine\n")
        result = self.staged("install")
        self.assertEqual(result.returncode, 1)
        self.assertIn("another command already exists", result.stderr)
        self.assertEqual(self.tree(), [".local/bin/profanity"])
        self.assertEqual(self.command.read_text(), "#!/bin/sh\necho mine\n")
        self.command.unlink()
        self.command.symlink_to("/bin/true")
        self.assertEqual(self.staged("install").returncode, 1)
        self.assertTrue(self.command.is_symlink())
        self.assertEqual(self.systemd_calls(), [])

    def test_an_incomplete_copy_refuses_to_install_and_writes_nothing(self):
        for missing, message in (("bin/mute-engine", "bin/mute-engine is missing"),
                                 ("assets/gnome-extension/extension.js", "extension.js is missing"),
                                 ("assets/mute-profanity.svg", "mute-profanity.svg is missing")):
            with self.subTest(missing=missing):
                copy = self.folder / ("copy-" + missing.replace("/", "-"))
                shutil.copytree(STAGE, copy)
                (copy / missing).unlink()
                result = self.run_program(copy / "bin/profanity", "install")
                self.assertEqual(result.returncode, 1)
                self.assertIn(message, result.stderr)
                self.assertEqual(self.tree(), [])

    def test_install_stops_before_writing_when_the_settings_window_cannot_start(self):
        copy = self.folder / "copy"
        shutil.copytree(STAGE, copy)
        (copy / "bin/mute-settings").write_text("#!/bin/sh\nexit 127\n")
        result = self.run_program(copy / "bin/profanity", "install")
        self.assertEqual(result.returncode, 1)
        self.assertIn("GTK 3 seems to be missing", result.stderr)
        self.assertIn("sudo apt install", result.stderr)
        self.assertEqual(self.tree(), [])

    def test_install_reports_a_session_without_systemd(self):
        self.mode("no-bus")
        result = self.staged("install")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("The session bus is unavailable. Enable the filter from your GNOME session.", result.stdout)
        self.assertTrue((self.app / "bin/profanity").exists())

    # ---- switching on and off ----

    def switch_on(self, sources="[('xkb', 'us'), ('xkb', 'ru')]", recent="@a(ss) []"):
        self.sources("sources", sources)
        self.sources("mru-sources", recent)
        self.install()
        result = self.installed("on")
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout + self.daemon_report())
        return result

    def daemon_report(self):
        log = self.folder / "ibus.log"
        return (f"\nsystemd stand-in: {self.systemd_calls()}\nsocket: {(self.folder / 'ibus.sock').exists()}"
                f"\nprograms: {self.engine_programs()}\nIBus log:\n{log.read_text() if log.exists() else '(none)'}")

    def test_on_loads_the_engines_switches_the_sources_and_typing_is_filtered(self):
        result = self.switch_on("[('xkb', 'us'), ('xkb', 'de'), ('xkb', 'ru'), ('ibus', 'mozc-jp')]",
                                "[('xkb', 'ru'), ('xkb', 'us')]")
        self.assertEqual(result.stdout.splitlines(), [
            "Russian and English now use Mute. Their order and other keyboard layouts were preserved.",
            "Super+Space switches languages. Ctrl+Shift+F12 pauses the filter.",
            "Full desktop cooldown: sign out and back in once to load the GNOME extension.",
            "Profanity filter: on"])
        self.assertEqual(self.systemd_calls(), ["--user daemon-reload", "--user restart " + SERVICE])
        self.assertEqual(self.sources(), "[('ibus', 'mute-en'), ('xkb', 'de'), ('ibus', 'mute-ru'), ('ibus', 'mozc-jp')]")
        self.assertEqual(self.sources("mru-sources"), "[('ibus', 'mute-ru'), ('ibus', 'mute-en')]")
        self.assertTrue(self.saved()["enabled"])
        # No source is selected yet, so nothing filters: the status says so.
        status = self.installed("status")
        self.assertEqual((status.stdout, status.returncode),
                         ("Profanity filter: off (background input guard is not active)\n", 0))
        self.assertEqual(self.installed("doctor").returncode, 1)

        typed = self.type_words("mute-en", "assume", "455", "hello", "fuck")
        self.assertEqual(typed["engine"], "mute-en")
        self.assertEqual(typed["kept"]["assume"], [False] * 6)
        self.assertEqual(typed["kept"]["455"], [False] * 3)
        self.assertEqual(typed["kept"]["hello"], [False] * 5)
        self.assertEqual(typed["kept"]["fuck"], [False, False, False, True])
        self.assertIn(str(self.app / "bin/mute-engine"), self.engine_programs())
        self.assertEqual(self.installed("status").stdout, "Profanity filter: on\n")
        self.assertIn("Reactions today: 1\n", self.installed("stats").stdout)
        doctor = self.installed("doctor")
        self.assertEqual(doctor.returncode, 0, doctor.stdout)
        for line in (f"Mute {VERSION}", "component: present", "dropin: present", "desktop: present",
                     "Settings window: present", "Mute input methods: loaded", "Current IBus method: mute-en",
                     "GNOME sources: [('ibus', 'mute-en'), ('xkb', 'de'), ('ibus', 'mute-ru'), ('ibus', 'mozc-jp')]",
                     "Status (source_active): The selected Mute source filters typing in applications that support IBus.",
                     "Full desktop cooldown: pending GNOME extension login"):
            self.assertIn(line + "\n", doctor.stdout)

        # A second "on" finds the engines loaded and restarts nothing.
        self.assertEqual(self.installed("on").returncode, 0)
        self.assertEqual(self.systemd_calls().count("--user restart " + SERVICE), 1)

        result = self.installed("off")
        self.assertEqual((result.returncode, result.stdout.splitlines()[-1]), (0, "Profanity filter: off"))
        self.assertEqual(self.sources(), "[('xkb', 'us'), ('xkb', 'de'), ('xkb', 'ru'), ('ibus', 'mozc-jp')]")
        self.assertEqual(self.sources("mru-sources"), "[('xkb', 'ru'), ('xkb', 'us')]")
        self.assertFalse(self.saved()["enabled"])
        self.assertEqual(self.installed("status").stdout, "Profanity filter: off\n")

    def test_russian_typing_is_filtered_by_the_russian_source(self):
        self.switch_on()
        typed = self.type_words("mute-ru", "привет", "\u0431\u043b\u044f\u0434\u044c")
        self.assertEqual(typed["engine"], "mute-ru")
        self.assertEqual(typed["kept"]["привет"], [False] * 6)
        self.assertTrue(typed["kept"]["\u0431\u043b\u044f\u0434\u044c"][-1])

    def test_on_adds_missing_languages_and_never_lists_a_source_twice(self):
        cases = (("[('xkb', 'us+dvorak')]", "[('xkb', 'us+dvorak'), ('ibus', 'mute-en'), ('ibus', 'mute-ru')]"),
                 ("[('xkb', 'us'), ('ibus', 'mute-en'), ('xkb', 'ru'), ('xkb', 'us')]",
                  "[('ibus', 'mute-en'), ('ibus', 'mute-ru')]"),
                 ("@a(ss) []", "[('ibus', 'mute-en'), ('ibus', 'mute-ru')]"))
        self.switch_on(cases[0][0])
        self.assertEqual(self.sources(), cases[0][1])
        for before, after in cases[1:]:
            with self.subTest(before=before):
                self.sources("sources", before)
                self.assertEqual(self.installed("on").returncode, 0)
                self.assertEqual(self.sources(), after)
        # Off maps both Mute sources back and keeps what the user added.
        self.sources("sources", "[('ibus', 'mute-ru'), ('xkb', 'fr'), ('ibus', 'mute-en'), ('xkb', 'ru')]")
        self.assertEqual(self.installed("off").returncode, 0)
        self.assertEqual(self.sources(), "[('xkb', 'ru'), ('xkb', 'fr'), ('xkb', 'us')]")

    def test_on_asks_the_shell_for_its_extension_and_uninstall_withdraws_it(self):
        schemas = subprocess.run(["gsettings", "list-schemas"], capture_output=True, text=True, timeout=10).stdout
        if "org.gnome.shell" not in schemas.split():
            self.skipTest("GNOME Shell is not installed here")
        self.setting("org.gnome.shell", "enabled-extensions", "['other@example']")
        self.setting("org.gnome.shell", "disabled-extensions", f"['{UUID}', 'third@example']")
        self.switch_on()
        self.assertEqual(self.setting("org.gnome.shell", "enabled-extensions"), f"['other@example', '{UUID}']")
        self.assertEqual(self.setting("org.gnome.shell", "disabled-extensions"), "['third@example']")
        self.assertEqual(self.installed("on").returncode, 0)
        self.assertEqual(self.setting("org.gnome.shell", "enabled-extensions"), f"['other@example', '{UUID}']")
        self.assertEqual(self.setting("org.gnome.shell", "disable-user-extensions"), "false")
        self.assertEqual(self.installed("uninstall").returncode, 0)
        self.assertEqual(self.setting("org.gnome.shell", "enabled-extensions"), "['other@example']")
        self.assertEqual(self.setting("org.gnome.shell", "disabled-extensions"), "['third@example']")

    def test_on_clears_a_pause(self):
        self.install()
        self.assertEqual(self.installed("pause", "30").returncode, 0)
        self.assertGreater(self.saved()["paused_until"], time.time())
        self.assertEqual(self.installed("on").returncode, 0)
        self.assertEqual(self.saved()["paused_until"], 0)

    def test_on_without_an_installation_restarts_nothing_and_keeps_the_sources(self):
        self.sources("sources", "[('xkb', 'us'), ('xkb', 'ru')]")
        result = self.staged("on")
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stderr, "Mute is not installed for this user. Run profanity install, then enable the filter.\n")
        self.assertNotIn("Profanity filter: on", result.stdout)
        self.assertEqual(self.systemd_calls(), [])
        self.assertEqual(self.sources(), "[('xkb', 'us'), ('xkb', 'ru')]")

    def test_a_failed_restart_leaves_the_sources_untouched(self):
        self.sources("sources", "[('xkb', 'us'), ('xkb', 'ru')]")
        self.install()
        self.mode("fail")
        result = self.installed("on")
        self.assertEqual(result.returncode, 1)
        self.assertIn("Could not restart IBus.", result.stderr)
        self.assertIn("Input sources were not changed.", result.stderr)
        self.assertEqual(self.sources(), "[('xkb', 'us'), ('xkb', 'ru')]")
        self.assertEqual(self.installed("status").stdout,
                         "Profanity filter: unavailable (desktop input service is not ready)\n")

    def test_a_restart_that_loads_nothing_is_reported_and_leaves_the_sources_untouched(self):
        self.sources("sources", "[('xkb', 'us'), ('xkb', 'ru')]")
        self.install()
        self.mode("idle")
        started = time.monotonic()
        result = self.installed("on")
        self.assertEqual(result.returncode, 1)
        self.assertIn("IBus restarted, but the Mute input methods are missing.", result.stderr)
        self.assertLess(time.monotonic() - started, 12)
        self.assertEqual(self.sources(), "[('xkb', 'us'), ('xkb', 'ru')]")

    def test_a_restart_that_never_returns_is_given_up_and_leaves_the_sources_untouched(self):
        self.sources("sources", "[('xkb', 'us'), ('xkb', 'ru')]")
        self.install()
        self.mode("hang")
        started = time.monotonic()
        result = self.installed("on", timeout=40)
        self.assertEqual(result.returncode, 1)
        self.assertIn("IBus did not restart in time.", result.stderr)
        self.assertLess(time.monotonic() - started, 20)
        self.assertEqual(self.sources(), "[('xkb', 'us'), ('xkb', 'ru')]")

    def test_status_of_a_switched_off_or_paused_filter_needs_no_desktop(self):
        self.assertEqual(self.staged("status").returncode, 1)
        self.assertEqual(self.staged("off").returncode, 0)
        result = self.staged("status", IBUS_ADDRESS="unix:path=/nonexistent/socket",
                             DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent/bus")
        self.assertEqual((result.stdout, result.returncode), ("Profanity filter: off\n", 0))

    # ---- removing ----

    def test_uninstall_restores_the_sources_removes_the_app_and_keeps_settings(self):
        self.switch_on("[('xkb', 'de'), ('xkb', 'us'), ('xkb', 'ru')]")
        self.assertEqual(self.sources(), "[('xkb', 'de'), ('ibus', 'mute-en'), ('ibus', 'mute-ru')]")
        self.assertEqual(self.installed("allow", "scunthorpe").returncode, 0)
        (self.config / "mute-profanity/wordlists/mine.txt").write_text("zorglub\n")
        result = self.run_program(self.command, "uninstall")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "Mute was removed. Dictionaries and settings were preserved. "
                                        "Sign out and back in to finish.\n")
        self.assertEqual(self.sources(), "[('xkb', 'de'), ('xkb', 'us'), ('xkb', 'ru')]")
        self.assertEqual(self.systemd_calls()[-1], "--user daemon-reload")
        left = self.tree()
        self.assertIn(".config/mute-profanity/config.json", left)
        self.assertIn(".config/mute-profanity/wordlists/mine.txt", left)
        self.assertEqual([name for name in left if not name.startswith(".config/")], [])
        self.assertFalse(self.app.exists())
        self.assertFalse((self.data / "gnome-shell/extensions" / UUID).exists())
        self.assertFalse((self.config / "systemd/user" / (SERVICE + ".d") / "60-mute-profanity.conf").exists())
        self.assertEqual(self.saved()["allow_words"], ["scunthorpe"])

    def test_uninstall_leaves_a_command_that_is_not_ours_and_works_without_an_installation(self):
        result = self.staged("uninstall")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.install()
        self.command.write_text("#!/bin/sh\necho mine\n")
        self.assertEqual(self.installed("uninstall").returncode, 0)
        self.assertEqual([name for name in self.tree() if not name.startswith(".config/glib-2.0/")],
                         [".local/bin/profanity"])
        self.assertEqual(self.command.read_text(), "#!/bin/sh\necho mine\n")

    # ---- the settings program ----

    def test_settings_program_reports_its_version_and_refuses_bad_arguments(self):
        program = STAGE / "bin/mute-settings"
        self.assertEqual(self.run_program(program, "--version").stdout, f"Mute {VERSION}\n")
        for arguments in (("--bogus",), ("--intervention", "soon"), ("--intervention", "inf"), ("extra",)):
            with self.subTest(arguments=arguments):
                result = self.run_program(program, *arguments)
                self.assertEqual(result.returncode, 2)
                self.assertIn("mute-settings:", result.stderr)
        result = self.run_program(program)
        self.assertEqual((result.returncode, result.stderr), (1, "Mute: no graphical session is available.\n"))
        result = self.staged("settings")
        self.assertEqual((result.returncode, result.stderr), (1, "Mute: no graphical session is available.\n"))


@unittest.skipUnless(ROOT and STAGE.name, "Run tools/test-linux.sh for the isolated checks of the C programs")
class LinuxProgramsInAnAwkwardHome(LinuxPrograms):
    """The same checks in a home folder whose name needs quoting everywhere."""

    home_name = "an app's \"home\" 100% $HOME `x` & more"


@unittest.skipUnless(ROOT and STAGE.name, "Run tools/test-linux.sh for the isolated checks of the C programs")
class LinuxPaths(unittest.TestCase):
    def run_staged(self, home, *arguments, **variables):
        environment = {**os.environ, "HOME": str(home), "MUTE_TEST_FOLDER": str(home.parent), **variables}
        return subprocess.run([str(STAGE / "bin/profanity"), *arguments], env=environment, capture_output=True,
                              text=True, timeout=30, stdin=subprocess.DEVNULL)

    def test_a_path_that_would_split_the_component_list_is_refused(self):
        home = Path(ROOT) / "paths-colon" / "a:b"
        home.mkdir(parents=True)
        result = self.run_staged(home, "install", PATH="/nonexistent:" + os.environ["PATH"])
        self.assertEqual(result.returncode, 1)
        self.assertIn("unsupported characters", result.stderr)
        self.assertEqual(list(home.iterdir()), [])

    def test_the_standard_folder_variables_are_followed(self):
        home = Path(ROOT) / "paths-xdg" / "home"
        data, config = home.parent / "data", home.parent / "config"
        home.mkdir(parents=True)
        fake = home.parent / "fakebin"
        fake.mkdir()
        (fake / "systemctl").write_text("#!/bin/sh\nexit 0\n")
        (fake / "systemctl").chmod(0o755)
        result = self.run_staged(home, "install", XDG_DATA_HOME=str(data), XDG_CONFIG_HOME=str(config),
                                 PATH=f"{fake}:{os.environ['PATH']}")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue((data / "mute-profanity/bin/profanity").exists())
        self.assertTrue((data / "applications/mute-profanity.desktop").exists())
        self.assertTrue((config / "systemd/user" / (SERVICE + ".d") / "60-mute-profanity.conf").exists())
        self.assertTrue((config / "mute-profanity/wordlists").is_dir())
        self.assertEqual([str(path.relative_to(home)) for path in home.rglob("*") if path.is_file()],
                         [".local/bin/profanity"])
        # A relative value is not a folder to trust: the default is used instead.
        other = Path(ROOT) / "paths-relative" / "home"
        other.mkdir(parents=True)
        result = self.run_staged(other, "install", XDG_DATA_HOME="relative/data", XDG_CONFIG_HOME="",
                                 PATH=f"{fake}:{os.environ['PATH']}")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue((other / ".local/share/mute-profanity/bin/profanity").exists())
        self.assertTrue((other / ".config/mute-profanity/wordlists").is_dir())


if __name__ == "__main__":
    unittest.main()
