"""Checks of the C settings and cooldown windows; run with ``tools/test-ui.sh``.

The windows are driven through ``build/settings-probe``, the settings program
built with a line protocol in place of its main function. The probe answers
what the windows would ask of the desktop itself, so these checks never read
or change input sources and never talk to IBus or the Shell.
"""

from __future__ import annotations

from datetime import date, timedelta
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time
import unittest
from unittest.mock import patch

PROBE = os.environ.get("MUTE_SETTINGS_PROBE", "")
REQUIRES_LOAD, SOURCE_ACTIVE = 1, 4
NOT_LOADED_RU = "Метод ввода ещё не загружен. Запустите фильтр кнопкой ниже."
NOT_LOADED_EN = "Mute input methods are not loaded. Enable the filter to load them."
KEY_ESCAPE, KEY_F12 = 0xFF1B, 0xFFC9
CONTROL_SHIFT = 1 | 4


class Probe:
    """One running settings probe."""

    def __init__(self, environment):
        self.process = subprocess.Popen([PROBE], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        env=environment, text=True, encoding="utf-8")
        ready = self.process.stdout.readline().strip()
        if ready != "ready":
            self.process.kill()
            raise RuntimeError(f"the settings probe did not start: {ready!r}")

    def __call__(self, *fields) -> dict:
        escaped = [str(field).replace("\\", "\\\\").replace("\n", "\\n").replace("\t", "\\t") for field in fields]
        self.process.stdin.write("\t".join(escaped) + "\n")
        self.process.stdin.flush()
        answer = self.process.stdout.readline()
        if not answer:
            raise RuntimeError(f"the settings probe stopped (status {self.process.wait()})")
        state = json.loads(answer)
        if "error" in state:
            raise RuntimeError(f"the settings probe refused {fields!r}")
        return state

    def stop(self) -> int:
        self.process.stdin.close()
        try:
            return self.process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.process.kill()
            return self.process.wait()
        finally:
            self.process.stdout.close()


@unittest.skipUnless(os.environ.get("MUTE_GTK_TEST") == "1" and PROBE,
                     "Run MUTE_SETTINGS_PROBE=build/settings-probe tools/test-ui.sh for isolated GTK checks")
class SettingsWindow(unittest.TestCase):
    language = "ru"

    def setUp(self):
        from mute_profanity import config, stats

        self.config, self.stats = config, stats
        temporary = tempfile.TemporaryDirectory(prefix="mute-gtk-config-")
        self.addCleanup(temporary.cleanup)
        self.folder = temporary.name
        environment = patch.dict(os.environ, {"XDG_CONFIG_HOME": temporary.name, "GSETTINGS_BACKEND": "memory"})
        environment.start()
        self.addCleanup(environment.stop)
        config.save(config.Settings(enabled=True, beep=False, ui_language=self.language))
        self.probes = []
        self.probe = self.start()
        self.state = self.probe("open")

    def start(self, **variables) -> Probe:
        # Warnings from GTK or GLib end the probe, so that none passes unseen.
        probe = Probe({**os.environ, "G_DEBUG": "fatal-criticals", **variables})
        self.probes.append(probe)
        return probe

    def tearDown(self):
        for probe in self.probes:
            self.assertEqual(probe.stop(), 0, "the settings probe ended abnormally")

    def wait_for(self, condition, description) -> dict:
        deadline = time.monotonic() + 5
        while True:
            state = self.probe("state")
            if condition(state):
                return state
            if time.monotonic() > deadline:
                self.fail(f"Timed out waiting for {description}")
            time.sleep(0.01)

    def saved_bytes(self) -> bytes:
        return self.config.config_path().read_bytes()

    def test_enabled_setting_requires_actual_activation(self):
        self.assertTrue(self.config.load().enabled)
        self.assertEqual(self.state["title"], "Тише / Mute")
        self.assertEqual(self.state["status"], NOT_LOADED_RU)
        self.assertTrue(self.state["setup_visible"])
        self.assertTrue(self.state["setup_sensitive"])
        self.assertEqual(self.state["launches"], 0)
        screenshot = os.environ.get("MUTE_GTK_SCREENSHOT")
        if screenshot:
            time.sleep(0.2)
            self.probe("picture", "settings", screenshot)
            self.assertGreater(Path(screenshot).stat().st_size, 1000)

    def test_start_button_runs_the_command_beside_the_settings_program(self):
        command = self.state["activation"]
        self.assertEqual(command[1:], ["on"])
        self.assertEqual(Path(command[0]), Path(PROBE).resolve().parent / "profanity")

    def test_immediate_reaction_defaults_to_on_and_is_saved(self):
        self.assertTrue(self.state["instant_trigger"])
        self.probe("click", "save")
        self.assertTrue(self.config.load().instant_trigger)

    def test_completed_word_mode_survives_save_and_reopen(self):
        self.probe("set", "instant_trigger", 0)
        self.probe("click", "save")
        self.assertFalse(self.config.load().instant_trigger)
        self.assertFalse(self.probe("open")["instant_trigger"])
        self.probe("set", "instant_trigger", 1)
        self.probe("click", "save")
        self.assertTrue(self.config.load().instant_trigger)

    def test_active_source_reports_background_operation(self):
        self.probe("desktop", SOURCE_ACTIVE)
        state = self.probe("refresh")
        self.assertIn("работает в фоне", state["status"])
        self.assertIn("можно закрыть", state["status"])
        self.assertIn("после нового входа в сеанс", state["status"])
        self.assertFalse(state["setup_visible"])
        self.probe("modal", 1)
        self.assertNotIn("после нового входа в сеанс", self.probe("refresh")["status"])
        self.assertEqual(state["launches"], 0)

    def test_closing_preferences_does_not_disable_background_filter(self):
        self.probe("desktop", SOURCE_ACTIVE)
        self.probe("refresh")
        self.assertEqual(self.probe("close")["quits"], 0)
        state = self.probe("state")
        self.assertFalse(state["open"])
        self.assertEqual(state["quits"], 1)
        self.assertEqual(state["launches"], 0)
        self.assertTrue(self.config.load().enabled)

    def test_activation_failure_is_reported_without_claiming_ready(self):
        failure = "Не удалось загрузить метод ввода (тест)."
        # The real asynchronous completion, with an inert child in place of
        # the command that changes the desktop.
        self.probe("activation", "/bin/sh", "-c", 'sleep 0.2; printf %s "$1" >&2; exit 7', "sh", failure)
        state = self.probe("click", "setup")
        self.assertTrue(state["setup_pending"])
        self.assertFalse(state["setup_sensitive"])
        self.assertTrue(state["enabled"])
        state = self.wait_for(lambda state: not state["setup_pending"], "activation failure feedback")
        self.assertEqual(state["launches"], 1)
        self.assertEqual(state["message"], failure)
        self.assertEqual(state["status"], NOT_LOADED_RU)
        self.assertTrue(state["setup_visible"])
        self.assertTrue(state["setup_sensitive"])

    def test_activation_success_is_confirmed(self):
        self.config.save(self.config.Settings(enabled=False, beep=False, ui_language="ru",
                                              paused_until=time.time() + 600))
        self.probe("open")
        self.probe("click", "setup")
        state = self.wait_for(lambda state: not state["setup_pending"], "activation feedback")
        self.assertEqual(state["message"], "Источники настроены. Текущий статус показан выше. Super+Space — сменить язык.")
        saved = self.config.load()
        self.assertTrue(saved.enabled)
        self.assertEqual(saved.paused_until, 0)

    def test_closing_the_window_while_the_filter_starts_is_harmless(self):
        self.probe("activation", "/bin/sh", "-c", "sleep 0.3")
        self.assertTrue(self.probe("click", "setup")["setup_pending"])
        self.probe("close")
        time.sleep(0.6)
        self.assertFalse(self.probe("state")["open"])

    def test_new_options_are_saved_and_shown_again(self):
        state = self.state
        self.assertTrue(state["erase_blocked"])
        self.assertFalse(state["filter_abbreviations"])
        self.assertTrue(state["track_stats"])
        self.assertEqual(state["pause_minutes"], 5)
        self.assertEqual(state["ui_language"], "ru")
        self.probe("set", "erase_blocked", 0)
        self.probe("set", "filter_abbreviations", 1)
        self.probe("set", "track_stats", 0)
        self.probe("set", "pause_minutes", 12)
        self.probe("set", "ui_language", "en")
        self.probe("set", "cooldown", 17)
        state = self.probe("click", "save")
        saved = self.config.load()
        self.assertEqual((saved.erase_blocked, saved.filter_abbreviations, saved.track_stats,
                          saved.pause_minutes, saved.ui_language, saved.cooldown_seconds),
                         (False, True, False, 12, "en", 17))
        self.assertEqual(state["message"], "Настройки сохранены.")
        state = self.probe("open")
        self.assertFalse(state["erase_blocked"])
        self.assertTrue(state["filter_abbreviations"])
        self.assertFalse(state["track_stats"])
        self.assertEqual(state["pause_minutes"], 12)
        self.assertEqual(state["cooldown"], 17)
        self.assertEqual(state["ui_language"], "en")

    def test_saving_keeps_what_the_background_changed_meanwhile(self):
        from dataclasses import replace

        until = time.time() + 900
        self.config.save(replace(self.config.load(), paused_until=until))
        self.probe("set", "beep", 1)
        self.probe("click", "save")
        saved = self.config.load()
        self.assertTrue(saved.beep)
        self.assertEqual(saved.paused_until, until)

    def test_interface_follows_the_chosen_language(self):
        self.assertEqual(self.state["pause_label"], "Пауза 5 мин")
        self.probe("set", "ui_language", "en")
        self.probe("click", "save")
        state = self.probe("open")
        self.assertEqual(state["pause_label"], "Pause 5 min")
        self.assertEqual(state["status"], NOT_LOADED_EN)
        self.assertEqual(self.probe("click", "save")["message"], "Settings saved.")
        self.probe("desktop", SOURCE_ACTIVE)
        self.assertIn("this window can be closed", self.probe("refresh")["status"])

    def test_automatic_language_follows_the_system(self):
        self.config.save(self.config.Settings(enabled=True, beep=False, ui_language="auto"))
        for locale, label in (("ru_RU.UTF-8", "Пауза 5 мин"), ("en_US.UTF-8", "Pause 5 min"),
                              ("de_DE.UTF-8", "Pause 5 min"), ("C", "Pause 5 min")):
            with self.subTest(locale=locale):
                self.assertEqual(self.start(LC_ALL=locale, LANGUAGE="")("open")["pause_label"], label)

    def test_pause_button_uses_the_chosen_length_and_resume_clears_it(self):
        self.assertFalse(self.state["resume_sensitive"])
        self.assertEqual(self.probe("set", "pause_minutes", 12)["pause_label"], "Пауза 12 мин")
        before = time.time()
        state = self.probe("click", "pause")
        saved = self.config.load()
        self.assertEqual(saved.pause_minutes, 12)
        self.assertAlmostEqual(saved.paused_until, before + 720, delta=5)
        self.assertEqual(state["message"], "Пауза включена на 12 мин.")
        self.assertTrue(state["resume_sensitive"])
        state = self.probe("click", "resume")
        self.assertEqual(self.config.load().paused_until, 0)
        self.assertFalse(state["resume_sensitive"])

    def test_pause_is_shown_in_the_status_of_a_running_filter(self):
        self.probe("desktop", SOURCE_ACTIVE)
        self.probe("modal", 1)
        state = self.probe("click", "pause")
        until = time.strftime("%H:%M", time.localtime(self.config.load().paused_until))
        self.assertIn(until, state["status"])
        self.assertNotIn("работает в фоне", state["status"])
        self.probe("set", "enabled", 0)
        state = self.probe("click", "save")
        self.assertTrue(state["setup_visible"])
        self.assertNotIn(until, state["status"])

    def test_word_check_tells_immediate_from_word_end_and_saves_nothing(self):
        before = self.saved_bytes()
        self.assertFalse(self.state["tester_open"])
        self.probe("set", "extra_words", "darn*\nheck")
        expected = (("assume", "Разрешено текущими правилами."),
                    ("455", "Разрешено текущими правилами."),
                    ("ass", "Будет заблокировано в конце слова · английская брань."),
                    ("fuck", "Будет заблокировано сразу · английская брань."),
                    ("\u0431\u043b\u044f\u0434\u044c", "Будет заблокировано сразу · русская брань."),
                    ("darned", "Будет заблокировано сразу · мои запрещённые слова."),
                    ("heck", "Будет заблокировано в конце слова · мои запрещённые слова."),
                    ("  heck  ", "Будет заблокировано в конце слова · мои запрещённые слова."),
                    ("", "Введите слово для проверки."))
        for word, result in expected:
            with self.subTest(word=word):
                self.probe("set", "test_entry", word)
                self.assertEqual(self.probe("click", "test")["test_result"], result)
        self.probe("set", "instant_trigger", 0)
        self.probe("set", "test_entry", "fuck")
        self.assertEqual(self.probe("click", "test")["test_result"],
                         "Будет заблокировано в конце слова · английская брань.")
        self.probe("set", "extra_words", "two words")
        self.assertIn("без пробелов", self.probe("click", "test")["test_result"])
        self.assertEqual(self.saved_bytes(), before)

    def test_status_line_takes_the_colour_of_the_state(self):
        from dataclasses import replace

        self.assertEqual(self.state["status_state"], "")
        self.probe("desktop", SOURCE_ACTIVE)
        self.assertEqual(self.probe("refresh")["status_state"], "active")
        self.config.save(replace(self.config.load(), paused_until=time.time() + 300))
        self.assertEqual(self.probe("refresh")["status_state"], "paused")
        self.config.save(replace(self.config.load(), paused_until=0, enabled=False))
        self.assertEqual(self.probe("refresh")["status_state"], "")

    def test_word_check_opens_unfolded_on_request(self):
        self.assertTrue(self.probe("open", "playground")["tester_open"])

    def test_invalid_personal_words_are_explained_and_not_saved(self):
        before = self.saved_bytes()
        cases = (("allow_words", "ass*", "без звёздочки"),
                 ("extra_words", "da*", "минимум 3 символов"),
                 ("extra_words", "two words", "без пробелов"),
                 ("extra_words", "x" * 129, "128 символов"))
        for editor, text, fragment in cases:
            with self.subTest(text=text[:12]):
                self.probe("set", "allow_words", "")
                self.probe("set", "extra_words", "")
                self.probe("set", editor, text)
                message = self.probe("click", "save")["message"]
                self.assertIn("Не удалось сохранить", message)
                self.assertIn(fragment, message)
                self.assertEqual(self.saved_bytes(), before)
        self.probe("set", "allow_words", "Assembly\nassembly")
        self.probe("set", "extra_words", "Darn*\r\nheck\u2028ёлки-палки\n\n")
        self.probe("click", "save")
        self.assertEqual(self.config.load().allow_words, ["assembly"])
        self.assertEqual(self.config.load().extra_words, ["darn*", "heck", "ёлки-палки"])
        state = self.probe("open")
        self.assertEqual(state["allow_words"], "assembly")
        self.assertEqual(state["extra_words"], "darn*\nheck\nёлки-палки")

    def test_counters_are_shown_and_reset_restarts_them(self):
        self.assertEqual(self.state["stats"], "Срабатываний пока не было.")
        self.assertFalse(self.state["reset_sensitive"])
        today = date.today()
        self.stats.start(today - timedelta(days=9))
        self.stats.record(today - timedelta(days=3))
        self.stats.record(today)
        state = self.probe("refresh")
        self.assertEqual(state["stats"], "Сегодня: 1 · За 7 дней: 2 · Всего: 2\nДней без брани: 0 · Рекорд: 6")
        self.assertTrue(state["reset_sensitive"])
        state = self.probe("click", "reset")
        self.assertEqual(state["stats"], "Сегодня: 0 · За 7 дней: 0 · Всего: 0\nДней без брани: 0 · Рекорд: 0")
        self.assertEqual(state["message"], "Счётчики сброшены.")
        self.assertEqual(self.stats.summary().since, today.isoformat())

    def test_cooldown_is_english_and_closes_at_deadline(self):
        state = self.probe("popup", 0.6)
        self.assertEqual(state["popup_title"], "Watch your language.")
        self.assertEqual(state["popup_countdown"], "Try again in 1 second.")
        self.assertFalse(state["popup_decorated"])
        self.assertTrue(state["popup_animated"])
        screenshot = os.environ.get("MUTE_GTK_SCREENSHOT")
        if screenshot:
            time.sleep(0.15)
            picture = str(Path(screenshot).with_name("mute-cooldown-fullscreen.png"))
            self.probe("picture", "popup", picture)
            self.assertGreater(Path(picture).stat().st_size, 1000)
        state = self.wait_for(lambda state: state["popup_closed"], "automatic cooldown dismissal")
        self.assertFalse(state["popup_grabbed"])

    def test_cooldown_shows_the_counters_and_the_strike(self):
        today = date.today()
        self.stats.start(today - timedelta(days=9))
        self.stats.record(today - timedelta(days=3))
        self.stats.record(today)
        state = self.probe("popup", 16, 2)
        # Today, the last seven days, and the longest clean run.
        self.assertEqual(state["popup_tally"], [1, 2, 6])
        self.assertEqual(state["popup_strike"], "STRIKE 2  ·  LONGER WAIT")
        self.assertEqual(state["popup_line"], self.lines()[2 % len(self.lines())])
        self.assertEqual(state["popup_countdown"], "Try again in 16 seconds.")

    def test_cooldown_line_changes_with_every_reaction(self):
        today = date.today()
        self.stats.start(today)
        seen = []
        for _ in range(len(self.lines())):
            self.stats.record(today)
            seen.append(self.probe("popup", 0.05)["popup_line"])
            self.wait_for(lambda state: state["popup_closed"], "the cooldown to end")
        self.assertEqual(sorted(seen), sorted(self.lines()))

    def test_first_strike_has_no_label_and_no_counters_when_counting_is_off(self):
        from dataclasses import replace

        self.stats.start(date.today())
        self.stats.record(date.today())
        self.config.save(replace(self.config.load(), track_stats=False))
        state = self.probe("popup", 8)
        self.assertEqual(state["popup_strike"], "")
        self.assertNotIn("popup_tally", state)
        self.assertIn(state["popup_line"], self.lines())
        self.config.save(replace(self.config.load(), enabled=False))
        self.wait_for(lambda state: state["popup_closed"], "the cooldown to end with the filter")
        self.config.save(replace(self.config.load(), enabled=True))
        # A repeat that is no longer than the base wait is a strike without the note.
        self.assertEqual(self.probe("popup", 8, 3)["popup_strike"], "STRIKE 3")

    def test_cooldown_without_animations_still_counts_down_and_closes(self):
        folder = Path(self.folder) / "gtk-3.0"
        folder.mkdir()
        (folder / "settings.ini").write_text("[Settings]\ngtk-enable-animations=0\n", encoding="utf-8")
        still = self.start()
        state = still("popup", 0.5)
        self.assertFalse(state["popup_animated"])
        self.assertEqual(state["popup_countdown"], "Try again in 1 second.")
        deadline = time.monotonic() + 5
        while not still("state")["popup_closed"]:
            self.assertLess(time.monotonic(), deadline, "the still cooldown did not close")
            time.sleep(0.01)

    def lines(self) -> list[str]:
        """The lines of the cooldown page, from the program's own table."""
        source = (Path(__file__).resolve().parent.parent / "src/linux/settings.c").read_text(encoding="utf-8")
        table = source.split("static const char *const COOLDOWN_LINES[] = {", 1)[1].split("};", 1)[0]
        return [json.loads(line.strip().rstrip(",")) for line in table.splitlines() if line.strip().startswith('"')]

    def test_cooldown_counts_whole_seconds_and_is_capped(self):
        self.assertEqual(self.probe("popup", 500)["popup_countdown"], "Try again in 60 seconds.")

    def test_cooldown_ends_when_the_filter_is_paused_or_turned_off(self):
        from dataclasses import replace

        self.probe("popup", 30)
        self.config.save(replace(self.config.load(), paused_until=time.time() + 300))
        self.wait_for(lambda state: state["popup_closed"], "the cooldown to end with the pause")
        self.config.save(replace(self.config.load(), paused_until=0))
        self.probe("popup", 30)
        time.sleep(0.5)
        self.assertFalse(self.probe("state")["popup_closed"])
        self.config.save(replace(self.config.load(), enabled=False))
        self.wait_for(lambda state: state["popup_closed"], "the cooldown to end with the filter")

    def test_no_key_dismisses_the_cooldown_or_pauses_the_filter(self):
        self.probe("popup", 10)
        for key, modifiers in ((KEY_ESCAPE, 0), (KEY_F12, 1), (KEY_F12, CONTROL_SHIFT)):
            self.assertFalse(self.probe("popup-key", key, modifiers)["popup_closed"])
        self.assertEqual(self.config.load().paused_until, 0)


if __name__ == "__main__":
    unittest.main()
