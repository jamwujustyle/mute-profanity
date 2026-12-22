"""Portable behavior checks; native Windows/Tk rendering needs Windows QA."""

from dataclasses import replace
import os
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

from mute_profanity import config, windows_ui
from mute_profanity.i18n import Texts


class Value:
    def __init__(self, value=""):
        self.value = value

    def get(self, *_args):
        return self.value

    def set(self, value):
        self.value = value


class WindowsPreferencesBehavior(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="mute-windows-ui-")
        self.addCleanup(directory.cleanup)
        environment = patch.dict(os.environ, {"XDG_CONFIG_HOME": directory.name})
        environment.start()
        self.addCleanup(environment.stop)
        self.window = windows_ui.Preferences.__new__(windows_ui.Preferences)
        self.window.text = Texts("en")
        self.window.flags = {field: Value(getattr(config.Settings(), field))
                             for field in windows_ui.Preferences.FLAGS}
        self.window.editors = {"allow_words": Value("assembly\nAssembly"), "extra_words": Value("myword")}
        self.window.cooldown = Value("8")
        self.window.pause_minutes = Value("5")
        self.window.pause_label = Value()
        self.window.language = Value("Automatic")
        self.window.language_codes = {"Automatic": "auto", "English": "en", "Русский": "ru"}
        self.window.stats_summary = Value()
        self.window.reset_button = Mock()
        self.window.test_entry = Value()
        self.window.test_result = Value()
        self.window.message = Value()
        self.window.status = Value()
        self.window.root = Mock()
        self.window.start_button = Mock()
        self.window.stop_button = Mock()
        self.window.closed = False
        self.window.process = None

    def test_save_preserves_pause_and_roundtrips_immediate_mode(self):
        pause = time.time() + 200
        config.save(replace(config.Settings(), paused_until=pause))
        self.window.flags["instant_trigger"].set(False)
        self.assertTrue(self.window._save())
        settings = config.load()
        self.assertFalse(settings.instant_trigger)
        self.assertEqual(settings.paused_until, pause)
        self.assertEqual(settings.allow_words, ["assembly"])
        self.assertEqual(settings.extra_words, ["myword"])
        self.window.flags["instant_trigger"].set(True)
        self.assertTrue(self.window._save())
        self.assertTrue(config.load().instant_trigger)

    def test_invalid_duration_does_not_overwrite_saved_settings(self):
        config.save(config.Settings(cooldown_seconds=12))
        self.window.cooldown.set("3.5")
        self.assertFalse(self.window._save())
        self.assertEqual(config.load().cooldown_seconds, 12)
        self.assertIn("whole number", self.window.message.get())

    def test_save_notifies_the_running_backend_to_reload(self):
        with patch("mute_profanity.windows.refresh", create=True, return_value=True) as refresh:
            self.assertTrue(self.window._save())
        refresh.assert_called_once()

    def test_running_process_is_distinguished_from_enabled_setting(self):
        with patch("mute_profanity.windows.is_ready", return_value=False):
            self.window._refresh_status()
        self.assertIn("not running", self.window.status.get())
        with patch("mute_profanity.windows.is_ready", return_value=True):
            self.window._refresh_status()
        self.assertIn("can close", self.window.status.get())
        config.save(config.Settings(enabled=False))
        with patch("mute_profanity.windows.is_ready", return_value=True):
            self.window._refresh_status()
        self.assertIn("filtering is disabled", self.window.status.get())

    def test_start_uses_packaged_command_builder_and_reports_failure(self):
        process = Mock(returncode=7)
        process.poll.return_value = 7
        process.communicate.return_value = ("", "Background startup failed.")
        with patch("mute_profanity.launch.command", return_value=["Mute.exe", "enable"]) as command:
            with patch.object(windows_ui.subprocess, "Popen", return_value=process) as spawn:
                self.window._start()
        command.assert_called_once_with("enable")
        self.assertEqual(spawn.call_args.args[0], ["Mute.exe", "enable"])
        self.assertTrue(config.load().enabled)
        self.window._poll_command()
        self.assertEqual(self.window.message.get(), "Background startup failed.")
        self.assertIsNone(self.window.process)

    def test_word_lists_reject_phrases_and_normalize_duplicates(self):
        self.assertEqual(windows_ui.word_lines("Example\nexample\n\n"), ["example"])
        with self.assertRaises(ValueError):
            windows_ui.word_lines("two words")
        self.assertEqual(windows_ui.word_lines("Darn*\nheck", blocked=True), ["darn*", "heck"])
        for text, blocked in (("darn*", False), ("da*", True), ("*darn", True), ("--", True)):
            with self.subTest(text=text), self.assertRaises(ValueError):
                windows_ui.word_lines(text, blocked=blocked)

    def test_new_options_roundtrip_and_invalid_ones_are_explained(self):
        for field in ("erase_blocked", "track_stats"):
            self.window.flags[field].set(False)
        self.window.flags["filter_abbreviations"].set(True)
        self.window.pause_minutes.set("12")
        self.window.language.set("Русский")
        self.window.editors["extra_words"].set("Darn*\nheck")
        self.assertTrue(self.window._save())
        saved = config.load()
        self.assertEqual((saved.erase_blocked, saved.track_stats, saved.filter_abbreviations,
                          saved.pause_minutes, saved.ui_language, saved.extra_words),
                         (False, False, True, 12, "ru", ["darn*", "heck"]))
        self.assertEqual(self.window.message.get(), "Settings saved.")
        for field, text, fragment in (("pause_minutes", "0", "1 to 120 minutes"),
                                      ("pause_minutes", "soon", "1 to 120 minutes"),
                                      ("cooldown", "61", "3 to 60 seconds")):
            with self.subTest(field=field, text=text):
                self.window.cooldown.set("8")
                self.window.pause_minutes.set("12")
                getattr(self.window, field).set(text)
                self.assertFalse(self.window._save())
                self.assertIn(fragment, self.window.message.get())
        self.window.cooldown.set("8")
        self.window.pause_minutes.set("12")
        self.window.editors["allow_words"].set("ass*")
        self.assertFalse(self.window._save())
        self.assertIn("without an asterisk", self.window.message.get())
        self.assertEqual(config.load(), saved)

    def test_pause_uses_the_chosen_length_and_the_button_names_it(self):
        self.window.pause_minutes.set("12")
        self.window._pause_length_changed()
        self.assertEqual(self.window.pause_label.get(), "Pause 12 min")
        self.window.pause_minutes.set("")
        self.window._pause_length_changed()
        self.assertEqual(self.window.pause_label.get(), "Pause 12 min")
        self.window._pause()
        self.assertIn("1 to 120 minutes", self.window.message.get())
        self.assertEqual(config.load().paused_until, 0)
        self.window.pause_minutes.set("12")
        before = time.time()
        self.window._pause()
        self.assertAlmostEqual(config.load().paused_until, before + 720, delta=5)
        self.assertEqual(self.window.message.get(), "Paused for 12 min.")
        self.window._resume()
        self.assertEqual(config.load().paused_until, 0)

    def test_word_check_tells_immediate_from_word_end_and_saves_nothing(self):
        config.save(config.Settings())
        before = config.config_path().read_bytes()
        self.window.editors["extra_words"].set("darn*")
        for word, result in (("assume", "Allowed by the current rules."),
                             ("455", "Allowed by the current rules."),
                             ("ass", "Blocked when the word ends · English profanity."),
                             ("fuck", "Blocked immediately · English profanity."),
                             ("darned", "Blocked immediately · your blocked words."),
                             (" ", "Type a word to check.")):
            with self.subTest(word=word):
                self.window.test_entry.set(word)
                self.window._test_word()
                self.assertEqual(self.window.test_result.get(), result)
        self.window.cooldown.set("x")
        self.window.test_entry.set("fuck")
        self.window._test_word()
        self.assertIn("Could not check", self.window.test_result.get())
        self.assertEqual(config.config_path().read_bytes(), before)

    def test_counters_are_shown_in_the_chosen_language_and_reset(self):
        from datetime import date, timedelta
        from mute_profanity import stats

        self.window._refresh_stats()
        self.assertEqual(self.window.stats_summary.get(), "No reactions have been counted yet.")
        self.window.reset_button.configure.assert_called_with(state="disabled")
        today = date.today()
        stats.start(today - timedelta(days=9))
        stats.record(today - timedelta(days=3))
        self.window._refresh_stats()
        self.assertEqual(self.window.stats_summary.get(),
                         "Today: 0 · Last 7 days: 1 · Total: 1\nDays without a reaction: 3 · Longest clean run: 6")
        self.window.reset_button.configure.assert_called_with(state="normal")
        self.window.text = Texts("ru")
        self.window._reset_stats()
        self.assertEqual(self.window.message.get(), "Счётчики сброшены.")
        self.assertEqual(self.window.stats_summary.get(),
                         "Сегодня: 0 · За 7 дней: 0 · Всего: 0\nДней без брани: 0 · Рекорд: 0")

    def test_status_is_translated(self):
        self.window.text = Texts("ru")
        with patch("mute_profanity.windows.is_ready", return_value=True):
            self.window._refresh_status()
        self.assertEqual(self.window.status.get(), "Фильтр работает в фоне. Окно настроек можно закрыть.")


class WindowsCooldownBehavior(unittest.TestCase):
    def setUp(self):
        self.window = windows_ui.Intervention.__new__(windows_ui.Intervention)
        self.window.root = Mock()
        self.window.closed = False
        self.window.deadline = 110
        self.window.duration = 10
        self.window.countdowns = [Value()]
        self.window.progress = [Mock()]
        self.settings = config.Settings(beep=False)
        self.load = patch.object(config, "load", side_effect=lambda: self.settings)
        self.load.start()
        self.addCleanup(self.load.stop)

    def test_english_countdown_and_automatic_resume(self):
        with patch.object(windows_ui.time, "monotonic", return_value=103):
            self.window._tick()
        self.assertEqual(self.window.countdowns[0].get(), "Try again in 7 seconds.")
        self.window.root.destroy.assert_not_called()
        with patch.object(windows_ui.time, "monotonic", return_value=110):
            self.window._tick()
        self.assertTrue(self.window.closed)
        self.window.root.destroy.assert_called_once()

    def test_escape_does_not_dismiss_and_emergency_pauses(self):
        self.window._key_press(SimpleNamespace(keysym="Escape", state=0))
        self.assertFalse(self.window.closed)
        with patch.object(config, "save") as save:
            self.window._key_press(SimpleNamespace(keysym="F12", state=0x0005))
        self.assertGreater(save.call_args.args[0].paused_until, time.time() + 290)
        self.assertTrue(self.window.closed)
        self.window.root.destroy.assert_called_once()

    def test_emergency_pause_uses_the_saved_length(self):
        self.settings = replace(self.settings, pause_minutes=30)
        before = time.time()
        with patch.object(config, "save") as save:
            self.window._key_press(SimpleNamespace(keysym="F12", state=0x0005))
        self.assertAlmostEqual(save.call_args.args[0].paused_until, before + 1800, delta=5)

    def test_backend_pause_dismisses_screen(self):
        self.settings = replace(self.settings, paused_until=time.time() + 300)
        with patch.object(windows_ui.time, "monotonic", return_value=103):
            self.window._tick()
        self.assertTrue(self.window.closed)
        self.window.root.destroy.assert_called_once()


if __name__ == "__main__":
    unittest.main()
