"""The reference key-handling policy that the C guard is compared with."""

from pathlib import Path
import tempfile
import time
import unittest

from mute_profanity.config import Settings
from mute_profanity.core import MAX_COMPOSITION, Matcher
from mute_profanity.policy import Controller, KeyEvent
from mute_profanity.wordlists import WordLists


def stem_rules(stem="novel*"):
    """Rules with one custom stem, as a dictionary file change would produce."""
    settings = Settings(escalate=False)
    with tempfile.TemporaryDirectory() as directory:
        Path(directory, "custom.txt").write_text(stem + "\n", encoding="utf-8")
        lists = WordLists(directory)
        lists.reload()
    return settings, Matcher(settings, lists)


class PolicyTests(unittest.TestCase):
    def setUp(self):
        self.controller = Controller(Settings(escalate=False))
        self.focus = (1, 2, 3)

    def key(self, text="", key="text", **kwargs):
        values = dict(text=text, key=key, focus=self.focus)
        values.update(kwargs)
        return self.controller.process(KeyEvent(**values), now=10, wall_time=100)

    def type(self, text):
        return [self.key(char) for char in text]

    def test_instant_suppresses_last_key_erases_only_forwarded_prefix(self):
        self.assertTrue(all(not d.suppress for d in self.type("fuc")))
        decision = self.key("k")
        self.assertTrue(decision.suppress)
        self.assertEqual(3, decision.erase)
        self.assertEqual(8, decision.seconds)
        self.assertEqual("", self.controller.text)
        self.assertTrue(self.key("a").suppress)
        self.assertTrue(self.key(key="boundary").suppress)

    def test_boundary_mode_removes_complete_word_and_blocks_submit(self):
        self.controller = Controller(Settings(instant_trigger=False, escalate=False))
        self.assertTrue(all(not d.suppress for d in self.type("блядь")))
        decision = self.key(key="boundary")
        self.assertTrue(decision.suppress)
        self.assertEqual(5, decision.erase)
        self.assertGreater(decision.seconds, 0)

    def test_modified_submit_checks_boundary_mode_and_deferred_allowed_prefix(self):
        for settings, text in ((Settings(instant_trigger=False, escalate=False), "fuck"),
                               (Settings(allow_words=["assembly"], escalate=False), "ass")):
            with self.subTest(text=text):
                self.controller = Controller(settings)
                self.assertTrue(all(not decision.suppress for decision in self.type(text)))
                self.assertFalse(self.key(key="modifier", shortcut=True).suppress)
                self.assertEqual(self.controller.text, text)
                decision = self.key(key="boundary", shortcut=True)
                self.assertTrue(decision.suppress)
                self.assertGreater(decision.seconds, 0)
                self.assertEqual(decision.erase, 0)

    def test_safe_boundary_backspace_repeats_and_metadata(self):
        self.type("hello")
        self.assertFalse(self.key(key="backspace").suppress)
        self.assertEqual("hell", self.controller.text)
        self.assertFalse(self.key(key="boundary").suppress)
        self.assertEqual("", self.controller.text)
        self.type("fuuuc")
        self.assertEqual(5, self.key("k").erase)

    def test_backspace_immediately_rechecks_changed_rules_and_erases_original_prefix(self):
        self.type("novelx")
        self.controller.update_rules(*stem_rules())
        decision = self.key(key="backspace")
        self.assertTrue(decision.suppress)
        self.assertEqual(decision.erase, 6)
        self.assertGreater(decision.seconds, 0)
        self.assertEqual(self.controller.text, "")

    def test_backspace_into_an_exact_word_waits_for_its_boundary(self):
        self.type("novelx")
        settings = Settings(extra_words=["novel"], escalate=False)
        self.controller.update_rules(settings, Matcher(settings))
        self.assertFalse(self.key(key="backspace").suppress)
        self.assertEqual(self.controller.text, "novel")
        decision = self.key(key="boundary")
        self.assertTrue(decision.suppress)
        self.assertEqual(decision.erase, 5)

    def test_immediate_mode_lets_ordinary_words_and_numbers_through(self):
        for word in ("assume", "assistant", "cocktail", "arsenal", "cumulative", "dickens", "hernia",
                     "ebitda", "xerox", "shiitake", "себя", "себе", "соскучился", "хулиган", "бляшка",
                     "херсон", "педикюр", "высшую", "4551234", "3614", "381", "a55", "eb1", "5ht"):
            with self.subTest(word=word):
                self.assertTrue(all(not decision.suppress for decision in self.type(word)))
                self.assertEqual(self.controller.text, word)
                self.assertFalse(self.key(key="boundary").suppress)
        self.assertEqual(self.controller.cooldown.strikes, 0)

    def test_ambiguous_word_is_rejected_at_its_boundary_and_only_it_is_erased(self):
        self.assertTrue(all(not decision.suppress for decision in self.type("hello,ass")))
        decision = self.key(key="boundary")
        self.assertTrue(decision.suppress)
        self.assertEqual(decision.erase, 3)
        self.assertGreater(decision.seconds, 0)
        self.controller.cooldown.cancel()
        # Punctuation closes the word too; that key itself is never forwarded.
        self.assertTrue(all(not decision.suppress for decision in self.type("ass")))
        decision = self.key(".")
        self.assertTrue(decision.suppress)
        self.assertEqual(decision.erase, 3)

    def test_settled_match_erases_the_word_not_the_text_joined_before_it(self):
        self.assertTrue(all(not decision.suppress for decision in self.type("path/to/fuc")))
        decision = self.key("k")
        self.assertTrue(decision.suppress)
        self.assertEqual(decision.erase, 3)

    def test_mouse_press_ends_the_word_before_it_can_reach_a_send_button(self):
        self.type("ass")
        decision = self.controller.pointer(self.focus, now=10, wall_time=100)
        self.assertTrue(decision.suppress)
        self.assertEqual(decision.erase, 3)
        self.assertGreater(decision.seconds, 0)
        self.assertEqual(self.controller.text, "")
        # During the cooldown every press is withheld; afterwards a safe word passes.
        self.assertTrue(self.controller.pointer(self.focus, now=11, wall_time=100).suppress)
        self.controller.cooldown.cancel()
        self.type("assume")
        decision = self.controller.pointer(self.focus, now=30, wall_time=100)
        self.assertEqual((decision.suppress, decision.erase, decision.seconds), (False, 0, 0))
        self.assertEqual(self.controller.text, "")
        # A press in another window or an unknown control never deletes.
        self.type("ass")
        self.assertEqual(self.controller.pointer((7, 8, 9), now=40, wall_time=100).erase, 0)
        self.controller.cooldown.cancel()
        self.type("ass")
        self.assertEqual(self.controller.pointer(self.focus, can_erase=False, now=50, wall_time=100).erase, 0)

    def test_mouse_press_is_ignored_while_paused_or_disabled(self):
        for settings in (Settings(enabled=False), Settings(paused_until=101)):
            self.controller = Controller(settings)
            self.type("ass")
            self.assertFalse(self.controller.pointer(self.focus, now=10, wall_time=100).suppress)

    def test_emergency_pause_uses_the_configured_length(self):
        self.controller = Controller(Settings(pause_minutes=12))
        self.assertTrue(self.key(key="unknown", emergency=True).pause)
        self.assertEqual(self.controller.local_pause_until, 100 + 12 * 60)

    def test_focus_mouse_navigation_and_shortcut_invalidate_deletion(self):
        for reset in ("focus", "mouse", "navigation", "shortcut", "dead", "unknown"):
            with self.subTest(reset=reset):
                self.controller = Controller(Settings(escalate=False))
                self.type("fuc")
                if reset == "focus":
                    self.key("k", focus=(4, 5, 6))
                elif reset == "mouse":
                    self.controller.reset()
                    self.key("k")
                else:
                    self.key(key=reset if reset != "shortcut" else "text", shortcut=reset == "shortcut")
                    self.key("k")
                self.assertEqual("k", self.controller.text)
                self.assertEqual(0, self.controller.cooldown.until)

    def test_erase_setting_off_blocks_without_deleting(self):
        self.controller = Controller(Settings(escalate=False, erase_blocked=False))
        self.type("fuc")
        decision = self.key("k")
        self.assertEqual((decision.suppress, decision.erase, decision.seconds), (True, 0, 8))
        self.controller = Controller(Settings(escalate=False, erase_blocked=False, instant_trigger=False))
        self.type("ass")
        decision = self.key(key="boundary")
        self.assertEqual((decision.suppress, decision.erase), (True, 0))
        self.controller = Controller(Settings(escalate=False, erase_blocked=False))
        self.type("ass")
        decision = self.controller.pointer(self.focus, now=10, wall_time=100)
        self.assertEqual((decision.suppress, decision.erase), (True, 0))

    def test_unknown_focus_and_uncertain_translation_never_delete(self):
        self.type("fuc")
        decision = self.key("k", can_erase=False)
        self.assertTrue(decision.suppress)
        self.assertEqual(0, decision.erase)
        for uncertain in ("é\u0301", "😀", "\u0301", "ab", "\ud800"):
            with self.subTest(uncertain=repr(uncertain)):
                self.controller = Controller()
                self.type("fuc")
                self.key(uncertain)
                self.assertEqual("", self.controller.text)
        self.controller = Controller()
        for char in "fuc":
            self.key(char, focus=None)
        self.assertEqual(0, self.key("k", focus=None).erase)

    def test_private_injected_disabled_and_paused_text_is_not_retained(self):
        for flag in ("private", "injected"):
            self.type("fuc")
            self.assertFalse(self.key("k", **{flag: True}).suppress)
            self.assertEqual("", self.controller.text)
        for settings in (Settings(enabled=False), Settings(paused_until=101)):
            self.controller = Controller(settings)
            self.assertTrue(all(not d.suppress for d in self.type("fuck")))
            self.assertEqual("", self.controller.text)

    def test_emergency_pause_cancels_and_remains_effective_after_stale_reload(self):
        self.type("fuc")
        self.key("k")
        decision = self.key(key="unknown", emergency=True)
        self.assertTrue(decision.pause)
        self.assertTrue(decision.suppress)
        self.assertFalse(self.controller.blocking(now=10, wall_time=100))
        self.controller.update_rules(Settings(), self.controller._rules[1])
        self.assertTrue(all(not d.suppress for d in self.type("fuck")))
        self.assertEqual("", self.controller.text)

    def test_explicit_resume_refresh_clears_local_emergency_pause(self):
        self.key(key="unknown", emergency=True)
        self.assertGreater(self.controller.local_pause_until, 100)
        self.controller.update_rules(Settings(), self.controller._rules[1], explicit_refresh=True)
        self.assertEqual(self.controller.local_pause_until, 0)
        self.type("fuc")
        self.assertTrue(self.key("k").suppress)

    def test_explicit_refresh_of_still_paused_settings_does_not_resume(self):
        self.key(key="unknown", emergency=True)
        settings = Settings(paused_until=time.time() + 300)
        self.controller.update_rules(settings, self.controller._rules[1], explicit_refresh=True)
        self.assertGreater(self.controller.local_pause_until, 100)
        self.assertFalse(self.controller.active(wall_time=100))

    def test_key_releases_are_not_suppressed_and_cooldown_expires(self):
        self.type("fuc")
        self.key("k")
        self.assertFalse(self.key("k", down=False).suppress)
        result = self.controller.process(KeyEvent("a", focus=self.focus), now=19, wall_time=100)
        self.assertFalse(result.suppress)
        self.assertEqual("a", self.controller.text)

    def test_allowlisted_completion_and_bounded_long_words(self):
        self.controller = Controller(Settings(allow_words=["assembly"]))
        self.assertTrue(all(not d.suppress for d in self.type("assembly")))
        self.assertFalse(self.key(key="boundary").suppress)
        self.controller = Controller()
        self.type("a" * (MAX_COMPOSITION + 500))
        self.assertLessEqual(len(self.controller.text), MAX_COMPOSITION)
        self.assertTrue(self.controller.suspended)
        self.assertFalse(self.key(key="boundary").suppress)
        self.assertFalse(self.controller.suspended)


if __name__ == "__main__":
    unittest.main()
