import datetime
import json
import os
import tempfile
import unittest
from unittest.mock import patch

from mute_profanity import stats


def day(text):
    return datetime.date.fromisoformat(text)


class StatsTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        environment = patch.dict(os.environ, {"XDG_CONFIG_HOME": temporary.name})
        environment.start()
        self.addCleanup(environment.stop)

    def test_empty_history_is_all_zero(self):
        self.assertEqual(stats.summary(day("2026-01-10")), stats.Summary())

    def test_counts_days_and_clean_runs(self):
        stats.start(day("2026-01-01"))
        self.assertEqual(stats.summary(day("2026-01-04")).clean_days, 3)
        self.assertEqual(stats.summary(day("2026-01-04")).best_clean_days, 3)
        for _ in range(3):
            stats.record(day("2026-01-05"))
        stats.record(day("2026-01-06"))
        result = stats.summary(day("2026-01-06"))
        self.assertEqual((result.total, result.today, result.week), (4, 1, 4))
        self.assertEqual((result.clean_days, result.best_clean_days), (0, 4))
        self.assertEqual((result.last_block, result.since), ("2026-01-06", "2026-01-01"))
        later = stats.summary(day("2026-01-20"))
        self.assertEqual((later.today, later.week, later.clean_days, later.best_clean_days), (0, 0, 14, 14))
        stats.record(day("2026-01-21"))
        self.assertEqual(stats.summary(day("2026-01-21")).best_clean_days, 15)
        self.assertEqual(stats.summary(day("2026-01-22")).clean_days, 1)

    def test_file_holds_only_dates_and_counts(self):
        stats.record(day("2026-02-02"))
        data = json.loads(stats.stats_path().read_text(encoding="utf-8"))
        self.assertEqual(set(data), {"started", "total", "best_clean_days", "days"})
        self.assertEqual(data["days"], {"2026-02-02": 1})
        self.assertEqual(stats.stats_path().stat().st_mode & 0o777, 0o600)

    def test_old_days_are_dropped_but_the_total_is_kept(self):
        stats.record(day("2024-01-01"))
        stats.record(day("2026-03-03"))
        data = json.loads(stats.stats_path().read_text(encoding="utf-8"))
        self.assertEqual(list(data["days"]), ["2026-03-03"])
        self.assertEqual(stats.summary(day("2026-03-03")).total, 2)

    def test_damaged_or_hostile_file_is_an_empty_history(self):
        stats.stats_path().parent.mkdir(parents=True, exist_ok=True)
        for content in ("{broken", "[]", json.dumps({"days": {"not-a-date": 5, "2026-01-01": "many"},
                                                    "total": -4, "started": 7, "best_clean_days": True})):
            with self.subTest(content=content):
                stats.stats_path().write_text(content, encoding="utf-8")
                result = stats.summary(day("2026-01-02"))
                self.assertEqual((result.total, result.today, result.clean_days), (0, 0, 0))
        stats.record(day("2026-01-02"))
        self.assertEqual(stats.summary(day("2026-01-02")).total, 1)

    def test_reset_removes_the_file(self):
        stats.record(day("2026-01-02"))
        stats.reset()
        self.assertFalse(stats.stats_path().exists())
        stats.reset()
        self.assertEqual(stats.summary(day("2026-01-02")), stats.Summary())

    def test_clock_moved_backwards_never_gives_negative_numbers(self):
        stats.record(day("2026-05-10"))
        result = stats.summary(day("2026-05-01"))
        self.assertEqual((result.clean_days, result.today), (0, 0))
        stats.record(day("2026-05-01"))
        self.assertGreaterEqual(stats.summary(day("2026-05-01")).best_clean_days, 0)


if __name__ == "__main__":
    unittest.main()
