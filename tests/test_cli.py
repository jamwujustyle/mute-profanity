from contextlib import redirect_stderr, redirect_stdout
from dataclasses import replace
from datetime import date, timedelta
import importlib.util
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
from types import SimpleNamespace

from mute_profanity import __version__, cli, config, desktop, gnome_modal, install, stats


class CommandTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        environment = patch.dict(os.environ, {"XDG_CONFIG_HOME": temporary.name})
        environment.start()
        self.addCleanup(environment.stop)
        config.save(config.Settings(allow_words=["example"], paused_until=123))

    def test_off_disables_saved_checking_releases_popup_and_restores_native_sources(self):
        with patch.object(desktop, "main", return_value=0) as backend, \
             patch.object(gnome_modal, "try_hide") as hide, redirect_stdout(io.StringIO()) as output:
            self.assertEqual(cli.switch(False), 0)
        self.assertFalse(config.load().enabled)
        self.assertEqual(config.load().paused_until, 0)
        self.assertEqual(config.load().allow_words, ["example"])
        backend.assert_called_once_with("disable")
        hide.assert_called_once_with()
        self.assertEqual(output.getvalue(), "Profanity filter: off\n")

    def test_on_clears_pause_and_enables_saved_checking(self):
        config.save(replace(config.load(), enabled=False, paused_until=9999999999))
        with patch.object(desktop, "main", return_value=0) as backend, redirect_stdout(io.StringIO()) as output:
            self.assertEqual(cli.switch(True), 0)
        self.assertTrue(config.load().enabled)
        self.assertEqual(config.load().paused_until, 0)
        self.assertEqual(config.load().allow_words, ["example"])
        backend.assert_called_once_with("enable")
        self.assertEqual(output.getvalue(), "Profanity filter: on\n")

    def test_status_off_needs_no_desktop_connection(self):
        config.save(replace(config.load(), enabled=False))
        with patch.object(desktop, "status") as inspect, redirect_stdout(io.StringIO()) as output:
            self.assertEqual(cli.status(), 0)
        inspect.assert_not_called()
        self.assertEqual(output.getvalue(), "Profanity filter: off\n")

    def test_status_reports_actual_input_guard_not_just_saved_preference(self):
        for ready, expected in ((True, "on"), (False, "off (background input guard is not active)")):
            with self.subTest(ready=ready), patch.object(desktop, "status", return_value=
                    SimpleNamespace(code="source_active" if ready else "ordinary_source", ready=ready)), \
                    redirect_stdout(io.StringIO()) as output:
                self.assertEqual(cli.status(), 0)
                self.assertEqual(output.getvalue(), f"Profanity filter: {expected}\n")

    def test_entrypoint_supports_short_and_existing_aliases(self):
        spec = importlib.util.spec_from_file_location("mute_command_entry", Path(__file__).parents[1] / "run.py")
        entry = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(entry)
        for name, enabled in (("on", True), ("enable", True), ("off", False), ("disable", False)):
            with self.subTest(name=name), patch.object(cli, "switch", return_value=0) as switch:
                self.assertEqual(entry.main([name]), 0)
                switch.assert_called_once_with(enabled)
        with patch.object(cli, "status", return_value=0) as status:
            self.assertEqual(entry.main(["status"]), 0)
            status.assert_called_once_with()

    def run_entry(self, *arguments):
        spec = importlib.util.spec_from_file_location("mute_command_entry", Path(__file__).parents[1] / "run.py")
        entry = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(entry)
        output, errors = io.StringIO(), io.StringIO()
        with redirect_stdout(output), redirect_stderr(errors):
            try:
                code = entry.main(list(arguments))
            except SystemExit as stop:
                code = stop.code
        return code, output.getvalue(), errors.getvalue()

    def test_check_explains_the_verdict_without_saving_anything(self):
        before = config.config_path().read_bytes()
        expected = (("assume", 0, "Allowed.\n"),
                    ("455", 0, "Allowed.\n"),
                    ("example", 0, "Allowed.\n"),
                    ("ass", 1, "Blocked when the word ends (English profanity).\n"),
                    ("fuck", 1, "Blocked immediately (English profanity).\n"),
                    ("\u0431\u043b\u044f\u0434\u044c", 1, "Blocked immediately (Russian profanity).\n"))
        for word, code, message in expected:
            with self.subTest(word=word):
                self.assertEqual(self.run_entry("check", word), (code, message, ""))
        self.assertEqual(config.config_path().read_bytes(), before)
        self.assertFalse(stats.stats_path().exists())

    def test_check_follows_the_completed_word_setting_and_personal_words(self):
        config.save(replace(config.load(), instant_trigger=False, extra_words=["darn", "grr*"]))
        self.assertEqual(self.run_entry("check", "fuck")[1], "Blocked when the word ends (English profanity).\n")
        self.assertEqual(self.run_entry("check", "darn")[1], "Blocked when the word ends (your blocked words).\n")
        self.assertEqual(self.run_entry("check", "darnit")[1], "Allowed.\n")
        self.assertEqual(self.run_entry("check", "grrr")[1], "Blocked when the word ends (your blocked words).\n")
        config.save(replace(config.load(), instant_trigger=True))
        self.assertEqual(self.run_entry("check", "grrr")[1], "Blocked immediately (your blocked words).\n")
        self.assertEqual(self.run_entry("check", "darn")[1], "Blocked when the word ends (your blocked words).\n")
        code, output, errors = self.run_entry("check")
        self.assertEqual((code, output), (2, ""))
        self.assertIn("Usage", errors)

    def test_allow_block_and_forget_edit_the_personal_lists(self):
        self.assertEqual(self.run_entry("allow", "Ass", "ass", "damn"), (0, "Allowed: ass, damn\n", ""))
        self.assertEqual(config.load().allow_words, ["example", "ass", "damn"])
        self.assertEqual(self.run_entry("check", "ass")[0], 0)
        self.assertEqual(self.run_entry("block", "ass", "darn"), (0, "Blocked: ass, darn\n", ""))
        self.assertEqual(config.load().allow_words, ["example", "damn"])
        self.assertEqual(config.load().extra_words, ["ass", "darn"])
        self.assertEqual(self.run_entry("words"),
                         (0, "Allowed words: example, damn\nBlocked words: ass, darn\n", ""))
        self.assertEqual(self.run_entry("forget", "darn", "example")[0], 0)
        self.assertEqual((config.load().allow_words, config.load().extra_words), (["damn"], ["ass"]))
        self.assertEqual(config.load().paused_until, 123)

    def test_word_commands_reject_phrases_and_overfull_lists_without_saving(self):
        before = config.config_path().read_bytes()
        for arguments in (("allow",), ("block", "two words"), ("allow", "x" * 129), ("allow", "ass*"),
                          ("block", "da*"), ("block", "*darn"), ("block", "***"), ("block", "--"), ("forget", " ")):
            with self.subTest(arguments=arguments):
                code, output, errors = self.run_entry(*arguments)
                self.assertEqual((code, output), (2, ""))
                self.assertIn("Usage", errors)
        config.save(replace(config.load(), extra_words=[f"word{number}" for number in range(1000)]))
        full = config.config_path().read_bytes()
        code, _output, errors = self.run_entry("block", "onemore")
        self.assertEqual(code, 1)
        self.assertIn("at most 1000", errors)
        self.assertEqual(config.config_path().read_bytes(), full)
        self.assertNotEqual(before, full)

    def test_pause_uses_the_saved_length_or_the_given_minutes_and_resume_ends_it(self):
        config.save(replace(config.load(), pause_minutes=7))
        with patch.object(gnome_modal, "try_hide") as hide, patch("time.time", return_value=1000.0):
            self.assertEqual(self.run_entry("pause"), (0, "Profanity filter: paused for 7 minutes\n", ""))
            self.assertEqual(config.load().paused_until, 1000.0 + 7 * 60)
            self.assertEqual(self.run_entry("pause", "1"), (0, "Profanity filter: paused for 1 minute\n", ""))
            self.assertEqual(config.load().paused_until, 1060.0)
            for wrong in (("pause", "0"), ("pause", "soon"), ("pause", "5", "6"), ("pause", "1441")):
                with self.subTest(wrong=wrong):
                    self.assertEqual(self.run_entry(*wrong)[0], 2)
            self.assertEqual(config.load().paused_until, 1060.0)
        self.assertEqual(hide.call_count, 2)
        self.assertEqual(self.run_entry("resume"), (0, "Profanity filter: pause ended\n", ""))
        self.assertEqual(config.load().paused_until, 0)
        self.assertTrue(config.load().enabled)

    def test_stats_reports_counters_and_reset_deletes_them(self):
        self.assertEqual(self.run_entry("stats"), (0, "No reactions have been counted yet.\n", ""))
        today = date.today()
        stats.start(today - timedelta(days=10))
        stats.record(today - timedelta(days=4))
        stats.record(today)
        stats.record(today)
        code, output, errors = self.run_entry("stats")
        self.assertEqual((code, errors), (0, ""))
        self.assertEqual(output.splitlines(), [
            "Reactions today: 2",
            "Last 7 days: 3",
            f"Total since {(today - timedelta(days=10)).isoformat()}: 3",
            "Days without a reaction: 0",
            "Longest clean run: 6 days",
        ])
        self.assertEqual(self.run_entry("stats", "--reset"), (0, "Counters were reset.\n", ""))
        fresh = stats.summary()
        self.assertEqual((fresh.total, fresh.since, fresh.best_clean_days), (0, today.isoformat(), 0))
        config.save(replace(config.load(), track_stats=False))
        self.assertEqual(self.run_entry("stats", "--reset")[0], 0)
        self.assertFalse(stats.stats_path().exists())
        self.assertEqual(self.run_entry("stats")[1],
                         "Counting is turned off in Settings.\nNo reactions have been counted yet.\n")

    def test_entrypoint_rejects_stray_arguments_and_reports_the_version(self):
        for arguments in (("status", "now"), ("words", "x"), ("check", "x", "--reset")):
            with self.subTest(arguments=arguments):
                code, output, errors = self.run_entry(*arguments)
                self.assertEqual((code, output), (2, ""))
                self.assertIn("error", errors)
        code, output, _errors = self.run_entry("--version")
        self.assertEqual((code, output), (0, f"Mute {__version__}\n"))

    def test_installed_launcher_preserves_paths_arguments_and_defaults_to_status(self):
        with tempfile.TemporaryDirectory() as directory:
            entry = Path(directory) / "an app's folder" / "run.py"
            entry.parent.mkdir()
            entry.write_text("import json,sys; print(json.dumps(sys.argv[1:]))\n")
            target = Path(directory) / "bin/profanity"
            install.install_cli(entry, target)
            for arguments, expected in (([], ["status"]), (["off"], ["off"]),
                                        (["a b", "$(literal)"], ["a b", "$(literal)"])):
                result = subprocess.run([str(target), *arguments], capture_output=True, text=True, check=True)
                self.assertEqual(json.loads(result.stdout), expected)

    def test_installer_preserves_an_unrelated_existing_command(self):
        with tempfile.TemporaryDirectory() as directory:
            target = Path(directory) / "profanity"
            target.write_text("another command\n")
            with self.assertRaises(ValueError):
                install.install_cli(Path(directory) / "run.py", target)
            self.assertEqual(target.read_text(), "another command\n")


if __name__ == "__main__":
    unittest.main()
