"""Preferences activation-state checks; run with ``tools/test-ui.sh``.

Desktop diagnostics and activation are replaced at their boundaries. The test
process never changes input sources or connects to the user's IBus daemon.
"""

from __future__ import annotations

import os
from pathlib import Path
import sys
import tempfile
import time
import traceback
from types import SimpleNamespace
import unittest
from unittest.mock import patch


def activation_status(*, ready=False):
    return SimpleNamespace(
        code="source_active" if ready else "requires_load",
        message="Метод ввода ещё не загружен. Запустите фильтр кнопкой ниже.",
        sources=(("ibus", "mute-en"), ("ibus", "mute-ru")) if ready else (),
        global_engine="mute-en" if ready else None,
        engines_ready=ready,
        ready=ready,
    )


class InstantTriggerConfiguration(unittest.TestCase):
    def test_legacy_settings_enable_immediate_reaction_by_default(self):
        from mute_profanity import config

        with tempfile.TemporaryDirectory(prefix="mute-legacy-config-") as directory:
            with patch.dict(os.environ, {"XDG_CONFIG_HOME": directory}):
                config.config_path().parent.mkdir(parents=True)
                config.config_path().write_text('{"enabled": true}\n', encoding="utf-8")
                self.assertTrue(config.load().instant_trigger)
                self.assertTrue(config.validated({"instant_trigger": "false"}).instant_trigger)


@unittest.skipUnless(os.environ.get("MUTE_GTK_TEST") == "1", "Run tools/test-ui.sh for isolated GTK checks")
class PreferencesActivation(unittest.TestCase):
    language = "ru"

    @classmethod
    def setUpClass(cls):
        from mute_profanity import config, desktop, ui

        from mute_profanity.i18n import Texts

        cls.config, cls.desktop, cls.ui, cls.ui_texts = config, desktop, ui, Texts
        available, _ = ui.Gtk.init_check(None)
        if not available:
            raise unittest.SkipTest("No isolated graphical display is available")
        css = ui.Gtk.CssProvider()
        css.load_from_data(ui._CSS)
        ui.Gtk.StyleContext.add_provider_for_screen(ui.Gdk.Screen.get_default(), css,
                                                   ui.Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        cls.context = ui.GLib.MainContext.default()
        cls.real_subprocess_new = ui.Gio.Subprocess.new

    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="mute-gtk-config-")
        self.addCleanup(temporary.cleanup)
        environment = patch.dict(os.environ, {"XDG_CONFIG_HOME": temporary.name,
                                               "GSETTINGS_BACKEND": "memory"})
        environment.start()
        self.addCleanup(environment.stop)
        self.config.save(self.config.Settings(enabled=True, beep=False, ui_language=self.language))
        self.status_mock = self.mock_boundary(self.desktop, "status", return_value=activation_status(), create=True)
        self.disable_mock = self.mock_boundary(self.desktop, "disable")
        self.popen_mock = self.mock_boundary(self.ui.subprocess, "Popen")
        self.spawn_mock = self.mock_boundary(self.ui.Gio.Subprocess, "new")
        self.quit_mock = self.mock_boundary(self.ui.Gtk, "main_quit")
        self.callback_errors = []
        previous_hook = sys.excepthook
        self.addCleanup(setattr, sys, "excepthook", previous_hook)
        sys.excepthook = lambda kind, error, trace: self.callback_errors.append(
            "".join(traceback.format_exception(kind, error, trace)))
        self.window = self.ui.Preferences()
        self.window.show_all()
        self.drain()

    def mock_boundary(self, target, name, **kwargs):
        operation = patch.object(target, name, **kwargs)
        result = operation.start()
        self.addCleanup(operation.stop)
        return result

    def tearDown(self):
        if self.window is not None:
            self.window.destroy()
            self.drain()
        self.assertEqual(self.callback_errors, [], "\n".join(self.callback_errors))
        self.disable_mock.assert_not_called()
        self.popen_mock.assert_not_called()

    def drain(self):
        while self.context.pending():
            self.context.iteration(False)

    def wait_for(self, condition, description):
        deadline = time.monotonic() + 3
        while not condition():
            if time.monotonic() > deadline:
                self.fail(f"Timed out waiting for {description}")
            self.drain()
            time.sleep(0.001)
        self.drain()

    def test_enabled_setting_requires_actual_activation(self):
        self.assertTrue(self.config.load().enabled)
        self.assertEqual(self.window.status.get_text(), self.status_mock.return_value.message)
        self.assertTrue(self.window.setup_button.get_visible())
        self.assertTrue(self.window.setup_button.get_sensitive())
        self.spawn_mock.assert_not_called()
        screenshot = os.environ.get("MUTE_GTK_SCREENSHOT")
        if screenshot:
            pixbuf = self.ui.Gdk.pixbuf_get_from_window(
                self.window.get_window(), 0, 0, self.window.get_allocated_width(),
                self.window.get_allocated_height())
            pixbuf.savev(str(Path(screenshot)), "png", [], [])

    def test_immediate_reaction_defaults_to_on_and_is_saved(self):
        self.assertTrue(self.window.instant_trigger.get_active())
        self.window._save()
        self.assertTrue(self.config.load().instant_trigger)

    def test_completed_word_mode_survives_save_and_reopen(self):
        self.window.instant_trigger.set_active(False)
        self.window._save()
        self.assertFalse(self.config.load().instant_trigger)
        self.window.destroy()
        self.window = self.ui.Preferences()
        self.window.show_all()
        self.drain()
        self.assertFalse(self.window.instant_trigger.get_active())
        self.window.instant_trigger.set_active(True)
        self.window._save()
        self.assertTrue(self.config.load().instant_trigger)

    def test_active_source_reports_background_operation(self):
        self.status_mock.return_value = activation_status(ready=True)
        self.window._refresh_status()
        self.assertIn("работает в фоне", self.window.status.get_text())
        self.assertIn("можно закрыть", self.window.status.get_text())
        self.assertFalse(self.window.setup_button.get_visible())
        self.spawn_mock.assert_not_called()

    def test_closing_preferences_does_not_disable_background_filter(self):
        self.status_mock.return_value = activation_status(ready=True)
        self.window._refresh_status()
        self.window.destroy()
        self.window = None
        self.drain()
        self.quit_mock.assert_called_once()
        self.spawn_mock.assert_not_called()
        self.disable_mock.assert_not_called()
        self.assertTrue(self.config.load().enabled)

    def test_activation_failure_is_reported_without_claiming_ready(self):
        failure = "Не удалось загрузить метод ввода (тест)."

        def local_failure(arguments, flags):
            self.assertEqual(arguments[-1], "enable")
            self.assertTrue(arguments[-2].endswith("run.py"))
            # Exercise Gio's real asynchronous completion, while replacing the
            # desktop-changing command with an inert local child process.
            return self.real_subprocess_new(
                ["/usr/bin/python3", "-c", "import sys; sys.stderr.write(sys.argv[1]); sys.exit(7)", failure], flags)

        self.spawn_mock.side_effect = local_failure
        self.window.setup_button.emit("clicked")
        self.assertTrue(self.window.setup_pending)
        self.assertFalse(self.window.setup_button.get_sensitive())
        self.wait_for(lambda: not self.window.setup_pending, "activation failure feedback")
        self.spawn_mock.assert_called_once()
        self.assertEqual(self.window.message.get_text(), failure)
        self.assertEqual(self.window.status.get_text(), self.status_mock.return_value.message)
        self.assertTrue(self.window.setup_button.get_visible())
        self.assertTrue(self.window.setup_button.get_sensitive())

    def reopen(self):
        self.window.destroy()
        self.window = self.ui.Preferences()
        self.window.show_all()
        self.drain()

    def set_words(self, view, text):
        view.get_buffer().set_text(text)

    def test_new_options_are_saved_and_shown_again(self):
        window = self.window
        self.assertTrue(window.erase_blocked.get_active())
        self.assertFalse(window.filter_abbreviations.get_active())
        self.assertTrue(window.track_stats.get_active())
        self.assertEqual(window.pause_minutes.get_value_as_int(), 5)
        self.assertEqual(window.ui_language.get_active_id(), "ru")
        window.erase_blocked.set_active(False)
        window.filter_abbreviations.set_active(True)
        window.track_stats.set_active(False)
        window.pause_minutes.set_value(12)
        window.ui_language.set_active_id("en")
        window._save()
        saved = self.config.load()
        self.assertEqual((saved.erase_blocked, saved.filter_abbreviations, saved.track_stats,
                          saved.pause_minutes, saved.ui_language), (False, True, False, 12, "en"))
        self.assertEqual(window.message.get_text(), "Настройки сохранены.")
        self.reopen()
        window = self.window
        self.assertFalse(window.erase_blocked.get_active())
        self.assertTrue(window.filter_abbreviations.get_active())
        self.assertFalse(window.track_stats.get_active())
        self.assertEqual(window.pause_minutes.get_value_as_int(), 12)
        self.assertEqual(window.ui_language.get_active_id(), "en")

    def test_interface_follows_the_chosen_language(self):
        self.assertEqual(self.window.pause_button.get_label(), "Пауза 5 мин")
        self.window.ui_language.set_active_id("en")
        self.window._save()
        self.reopen()
        self.assertEqual(self.window.pause_button.get_label(), "Pause 5 min")
        self.assertEqual(self.window.status.get_text(),
                         self.desktop.status_message_en(self.status_mock.return_value))
        self.window._save()
        self.assertEqual(self.window.message.get_text(), "Settings saved.")
        self.status_mock.return_value = activation_status(ready=True)
        self.window._refresh_status()
        self.assertIn("this window can be closed", self.window.status.get_text())
        with patch.dict(os.environ, {"LC_ALL": "ru_RU.UTF-8"}):
            self.assertEqual(self.ui_texts("auto").language, "ru")
        with patch.dict(os.environ, {"LC_ALL": "en_US.UTF-8"}):
            self.assertEqual(self.ui_texts("auto").language, "en")

    def test_pause_button_uses_the_chosen_length_and_resume_clears_it(self):
        self.window.pause_minutes.set_value(12)
        self.assertEqual(self.window.pause_button.get_label(), "Пауза 12 мин")
        before = time.time()
        self.window.pause_button.emit("clicked")
        saved = self.config.load()
        self.assertEqual(saved.pause_minutes, 12)
        self.assertAlmostEqual(saved.paused_until, before + 720, delta=5)
        self.assertEqual(self.window.message.get_text(), "Пауза включена на 12 мин.")
        self.window.resume_button.emit("clicked")
        self.assertEqual(self.config.load().paused_until, 0)

    def test_word_check_tells_immediate_from_word_end_and_saves_nothing(self):
        before = self.config.config_path().read_bytes()
        self.set_words(self.window.extra_words, "darn*\nheck")
        expected = (("assume", "Разрешено текущими правилами."),
                    ("455", "Разрешено текущими правилами."),
                    ("ass", "Будет заблокировано в конце слова · английская брань."),
                    ("fuck", "Будет заблокировано сразу · английская брань."),
                    ("\u0431\u043b\u044f\u0434\u044c", "Будет заблокировано сразу · русская брань."),
                    ("darned", "Будет заблокировано сразу · мои запрещённые слова."),
                    ("heck", "Будет заблокировано в конце слова · мои запрещённые слова."),
                    ("", "Введите слово для проверки."))
        for word, result in expected:
            with self.subTest(word=word):
                self.window.test_entry.set_text(word)
                self.window.test_entry.emit("activate")
                self.assertEqual(self.window.test_result.get_text(), result)
        self.window.instant_trigger.set_active(False)
        self.window.test_entry.set_text("fuck")
        self.window.test_entry.emit("activate")
        self.assertEqual(self.window.test_result.get_text(), "Будет заблокировано в конце слова · английская брань.")
        self.assertEqual(self.config.config_path().read_bytes(), before)

    def test_invalid_personal_words_are_explained_and_not_saved(self):
        before = self.config.config_path().read_bytes()
        cases = ((self.window.allow_words, "ass*", "без звёздочки"),
                 (self.window.extra_words, "da*", "минимум 3 символов"),
                 (self.window.extra_words, "two words", "без пробелов"),
                 (self.window.extra_words, "x" * 129, "128 символов"))
        for view, text, fragment in cases:
            with self.subTest(text=text[:12]):
                self.set_words(self.window.allow_words, "")
                self.set_words(self.window.extra_words, "")
                self.set_words(view, text)
                self.window._save()
                self.assertIn("Не удалось сохранить", self.window.message.get_text())
                self.assertIn(fragment, self.window.message.get_text())
                self.assertEqual(self.config.config_path().read_bytes(), before)
        self.set_words(self.window.allow_words, "Assembly\nassembly")
        self.set_words(self.window.extra_words, "Darn*\nheck")
        self.window._save()
        self.assertEqual(self.config.load().allow_words, ["assembly"])
        self.assertEqual(self.config.load().extra_words, ["darn*", "heck"])

    def test_counters_are_shown_and_reset_restarts_them(self):
        from datetime import date, timedelta
        from mute_profanity import stats

        self.assertEqual(self.window.stats_summary.get_text(), "Срабатываний пока не было.")
        self.assertFalse(self.window.reset_button.get_sensitive())
        today = date.today()
        stats.start(today - timedelta(days=9))
        stats.record(today - timedelta(days=3))
        stats.record(today)
        self.window._update_status()
        self.assertEqual(self.window.stats_summary.get_text(),
                         "Сегодня: 1 · За 7 дней: 2 · Всего: 2\nДней без брани: 0 · Рекорд: 6")
        self.assertTrue(self.window.reset_button.get_sensitive())
        self.window.reset_button.emit("clicked")
        self.assertEqual(self.window.stats_summary.get_text(),
                         "Сегодня: 0 · За 7 дней: 0 · Всего: 0\nДней без брани: 0 · Рекорд: 0")
        self.assertEqual(self.window.message.get_text(), "Счётчики сброшены.")
        self.assertEqual(stats.summary().since, today.isoformat())

    def test_emergency_pause_on_the_cooldown_uses_the_saved_length(self):
        from dataclasses import replace

        self.config.save(replace(self.config.load(), pause_minutes=30))
        popup = self.ui.Intervention(10)
        self.addCleanup(lambda: None if popup.closed else popup.destroy())
        popup.show_all()
        self.drain()
        modifiers = self.ui.Gdk.ModifierType.CONTROL_MASK | self.ui.Gdk.ModifierType.SHIFT_MASK
        before = time.time()
        popup._key_press(popup, SimpleNamespace(keyval=self.ui.Gdk.KEY_F12, state=modifiers))
        self.assertTrue(popup.closed)
        self.assertAlmostEqual(self.config.load().paused_until, before + 1800, delta=5)

    def test_cooldown_is_english_and_closes_at_deadline(self):
        popup = self.ui.Intervention(0.4)
        self.addCleanup(lambda: None if popup.closed else popup.destroy())
        popup.show_all()
        self.drain()
        self.assertEqual(popup.get_title(), "Watch your language.")
        self.assertIn("Try again in", popup.countdown.get_text())
        self.assertFalse(popup.get_decorated())
        screenshot = os.environ.get("MUTE_GTK_SCREENSHOT")
        if screenshot:
            rendered = time.monotonic() + 0.08
            self.wait_for(lambda: time.monotonic() >= rendered, "the fullscreen frame to render")
            pixbuf = self.ui.Gdk.pixbuf_get_from_window(
                popup.get_window(), 0, 0, popup.get_allocated_width(), popup.get_allocated_height())
            pixbuf.savev(str(Path(screenshot).with_name("mute-cooldown-fullscreen.png")), "png", [], [])
        self.wait_for(lambda: popup.closed, "automatic cooldown dismissal")
        self.assertIsNone(popup.grabbed_seat)

    def test_cooldown_ignores_escape_and_allows_emergency_pause(self):
        popup = self.ui.Intervention(10)
        self.addCleanup(lambda: None if popup.closed else popup.destroy())
        popup.show_all()
        self.drain()
        popup._key_press(popup, SimpleNamespace(keyval=self.ui.Gdk.KEY_Escape, state=0))
        self.assertFalse(popup.closed)
        modifiers = self.ui.Gdk.ModifierType.CONTROL_MASK | self.ui.Gdk.ModifierType.SHIFT_MASK
        popup._key_press(popup, SimpleNamespace(keyval=self.ui.Gdk.KEY_F12, state=modifiers))
        self.assertTrue(popup.closed)
        self.assertGreater(self.config.load().paused_until, time.time() + 290)
        self.assertIsNone(popup.grabbed_seat)


if __name__ == "__main__":
    unittest.main()
