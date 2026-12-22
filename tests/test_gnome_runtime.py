"""Actual GNOME Shell runtime checks; use only tools/test-gnome.sh.

No keyboard/mouse events are injected. The private Shell (nested on a
disposable Xvfb display through GNOME 48, headless from GNOME 49) uses a
private session bus, temporary XDG directories and memory settings.
"""

import os
from pathlib import Path
import subprocess
import time
import unittest


_RUN = os.environ.get("MUTE_GNOME_RUNTIME") == "1"


def shell_command(options: str | None = None) -> list[str]:
    """A private Shell for the installed GNOME: nested through 48, headless from 49."""
    if options is None:
        options = subprocess.run(["gnome-shell", "--help-all"], capture_output=True, text=True,
                                 timeout=10).stdout
    command = ["gnome-shell", "--wayland", "--no-x11", "--mode=user",
               "--wayland-display=mute-runtime-test"]
    if "--nested" in options:
        command.insert(1, "--nested")
    else:
        # GNOME 49 removed the nested backend. A headless Shell with one
        # virtual monitor needs no display at all and claims no real seat.
        command[1:1] = ["--headless", "--virtual-monitor", "1280x720"]
    if "--sm-disable" in options:
        command.append("--sm-disable")
    return command


@unittest.skipUnless(_RUN, "Run tools/test-gnome.sh for isolated GNOME modal checks")
class GnomeRuntimeTests(unittest.TestCase):
    def test_real_shell_show_hide_countdown_and_extension_lifecycle(self):
        from gi.repository import Gio, GLib

        root = Path(os.environ.get("MUTE_GNOME_TEST_ROOT", ""))
        self.assertEqual(root.parent, Path("/tmp"))
        self.assertTrue(root.name.startswith("mute-gnome-test."))
        self.assertEqual(os.environ.get("XDG_RUNTIME_DIR"), str(root / "runtime"))
        self.assertEqual(os.environ.get("GSETTINGS_BACKEND"), "memory")
        self.assertTrue(os.environ.get("DISPLAY", "").startswith(":"))
        self.assertEqual(os.environ.get("MUTE_GNOME_PRIVATE_DBUS"), "1")
        self.assertNotIn("/run/user/", os.environ.get("DBUS_SESSION_BUS_ADDRESS", ""))
        self.assertIn(str(root / "session-bus.sock"), os.environ.get("DBUS_SESSION_BUS_ADDRESS", ""))
        self.assertEqual(os.environ.get("DBUS_SYSTEM_BUS_ADDRESS"), os.environ.get("DBUS_SESSION_BUS_ADDRESS"))
        log_path = root / "shell.log"
        with log_path.open("w+") as log:
            shell = subprocess.Popen(shell_command(), stdin=subprocess.DEVNULL, stdout=log,
                                     stderr=subprocess.STDOUT)
            try:
                connection = Gio.bus_get_sync(Gio.BusType.SESSION, None)
                bus_name = "org.gnome.Shell"
                path = "/org/gnome/Shell/Extensions/MuteProfanity"
                interface = "org.gnome.Shell.Extensions.MuteProfanity"

                def call(method, value=None, response="()", timeout=1000):
                    return connection.call_sync(
                        bus_name, path, interface, method, value,
                        GLib.VariantType.new(response), Gio.DBusCallFlags.NO_AUTO_START,
                        timeout, None,
                    ).unpack()

                deadline = time.monotonic() + 20
                while True:
                    try:
                        result = connection.call_sync(
                            bus_name, path, "org.freedesktop.DBus.Introspectable", "Introspect",
                            None, GLib.VariantType.new("(s)"), Gio.DBusCallFlags.NO_AUTO_START,
                            300, None,
                        ).unpack()[0]
                        if interface in result:
                            break
                    except GLib.Error:
                        pass
                    if shell.poll() is not None or time.monotonic() >= deadline:
                        log.flush()
                        self.fail("Private GNOME did not export the extension:\n" + log_path.read_text())
                    time.sleep(0.1)

                def search_state():
                    return connection.call_sync(
                        bus_name, "/org/gnome/Shell/Extensions/MuteProfanityTest",
                        "org.gnome.Shell.Extensions.MuteProfanityTest", "SearchState", None,
                        GLib.VariantType.new("(uuubb)"), Gio.DBusCallFlags.NO_AUTO_START,
                        500, None,
                    ).unpack()

                hints, original_hints, sensitive_bit, masked, originally_masked = search_state()
                self.assertTrue(hints & sensitive_bit, "Overview search was not marked for input-method bypass")
                self.assertEqual(hints, original_hints | sensitive_bit)
                self.assertFalse(originally_masked, "The private test search field started password-masked")
                self.assertFalse(masked, "The search compatibility hint masked the field")

                def toggle_extension(method):
                    return connection.call_sync(
                        bus_name, "/org/gnome/Shell", "org.gnome.Shell.Extensions", method,
                        GLib.Variant("(s)", ("mute-profanity@local",)),
                        GLib.VariantType.new("(b)"), Gio.DBusCallFlags.NO_AUTO_START,
                        500, None,
                    ).unpack()

                self.assertEqual((True,), toggle_extension("DisableExtension"))
                restore_deadline = time.monotonic() + 2
                while True:
                    hints, baseline, _bit, masked, originally_masked = search_state()
                    if hints == baseline:
                        break
                    self.assertLess(time.monotonic(), restore_deadline, "Disabling the extension did not restore search hints")
                    time.sleep(0.05)
                self.assertEqual(masked, originally_masked)
                self.assertEqual((True,), toggle_extension("EnableExtension"))
                enable_deadline = time.monotonic() + 2
                while True:
                    hints, baseline, bit, masked, originally_masked = search_state()
                    if hints & bit:
                        break
                    self.assertLess(time.monotonic(), enable_deadline, "Re-enabling did not mark overview search")
                    time.sleep(0.05)
                self.assertEqual(hints, baseline | bit)
                self.assertEqual(masked, originally_masked)

                self.assertEqual((True,), call("Show", GLib.Variant("(u)", (2,)), "(b)"))
                self.assertIsNone(shell.poll(), "Nested Shell exited during its modal grab")
                allocation_deadline = time.monotonic() + 0.75
                while True:
                    exists, grabbed, width, height, stage_width, stage_height = call("Probe", response="(bbuuuu)")
                    # Before its first layout pass the actor reports the size
                    # of its card. Wait for the stage-bound allocation itself.
                    if width and (width, height) == (stage_width, stage_height):
                        break
                    if time.monotonic() >= allocation_deadline:
                        self.assertTrue(width and height, "Modal actor was not allocated")
                        break
                    time.sleep(0.05)
                self.assertTrue(exists)
                self.assertTrue(grabbed, "ModalDialog did not retain its keyboard/pointer grab")
                self.assertGreater(stage_width, 0)
                self.assertGreater(stage_height, 0)
                self.assertEqual((stage_width, stage_height), (width, height), "Modal does not cover the stage")
                time.sleep(2.5)
                self.assertIsNone(shell.poll(), "Nested Shell exited after countdown expiry")
                exists, grabbed, *_ = call("Probe", response="(bbuuuu)")
                self.assertFalse(exists, "Countdown expiry did not destroy its modal actor")
                self.assertFalse(grabbed, "Countdown expiry left a seat grab behind")
                self.assertEqual((), call("Hide"))  # Safe even after expiry.
                self.assertEqual((True,), call("Show", GLib.Variant("(u)", (1,)), "(b)"))
                self.assertEqual((), call("Hide"))
                self.assertEqual((False, False), call("Probe", response="(bbuuuu)")[:2])
                # The same with the strike and the counters the page shows, and
                # with details that are not numbers at all.
                details = {name: GLib.Variant("u", value) for name, value in
                           (("strikes", 3), ("base", 8), ("counted", 1), ("today", 4), ("week", 9),
                            ("best", 12), ("total", 30))}
                self.assertEqual((True,), call("Present", GLib.Variant("(ua{sv})", (2, details)), "(b)"))
                self.assertEqual((True, True), call("Probe", response="(bbuuuu)")[:2])
                self.assertEqual((), call("Hide"))
                odd = {"strikes": GLib.Variant("s", "many"), "today": GLib.Variant("d", -2.5),
                       "counted": GLib.Variant("b", True), "unknown": GLib.Variant("as", ["x"])}
                self.assertEqual((True,), call("Present", GLib.Variant("(ua{sv})", (1, odd)), "(b)"))
                self.assertEqual((True, True), call("Probe", response="(bbuuuu)")[:2])
                self.assertEqual((), call("Hide"))
                self.assertEqual((False, False), call("Probe", response="(bbuuuu)")[:2])
                probe = os.environ.get("MUTE_MODAL_PROBE")
                if probe:
                    # The same calls from the C client that the engine is built with.
                    def client(*arguments):
                        return subprocess.run([probe, *arguments], capture_output=True, text=True,
                                              timeout=10).stdout.strip()

                    self.assertEqual(client("available"), "true")
                    self.assertEqual(client("show", "1.2"), "true")
                    self.assertEqual((True, True), call("Probe", response="(bbuuuu)")[:2])
                    self.assertEqual(client("hide"), "true")
                    self.assertEqual(client("present", "2", "2", "8", "4", "9", "12"), "true")
                    self.assertEqual((True, True), call("Probe", response="(bbuuuu)")[:2])
                    self.assertEqual(client("hide"), "true")
                    self.assertEqual((False, False), call("Probe", response="(bbuuuu)")[:2])
                    self.assertEqual(client("show", "nan"), "false")
                    self.assertEqual((False, False), call("Probe", response="(bbuuuu)")[:2])
                    self.assertEqual(client("show", "0.2"), "true")
                    self.assertEqual(client("disable"), "true")
                    self.assertEqual((False, False), call("Probe", response="(bbuuuu)")[:2])
                    self.assertEqual(client("enable"), "true")
                    print("C client: availability, Show, Present, Hide and release on disable passed.")
                log.flush()
                output = log_path.read_text()
                for failure in ("Mute cooldown cleanup failed", "Mute cooldown was closed after a dialog error",
                                "Mute cooldown page could not be", "has been already disposed",
                                "JS ERROR: Extension mute-profanity@local", "Error: Mute"):
                    self.assertNotIn(failure, output)
                version = subprocess.run(["gnome-shell", "--version"], capture_output=True, text=True,
                                         timeout=10).stdout.strip()
                print(f"Private {version}: Show acquired full-stage modal; expiry released/destroyed it; "
                      "Hide/re-grab passed.")
                print("Overview search: bypass hint set without masking; actual disable restored original hints; re-enable passed.")
            except Exception as error:
                log.flush()
                self.fail(f"{error}\nPrivate GNOME log:\n" + log_path.read_text()[-16000:])
            finally:
                shell.terminate()
                try:
                    shell.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    shell.kill()
                    shell.wait(timeout=2)


if __name__ == "__main__":
    unittest.main()
