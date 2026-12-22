import importlib.util
from pathlib import Path
import tempfile
import unittest

from mute_profanity import __version__

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("release_notes", ROOT / "tools/release-notes.py")
release_notes = importlib.util.module_from_spec(spec)
spec.loader.exec_module(release_notes)


class ReleaseNotesTests(unittest.TestCase):
    def tree(self, root: Path, *, version="1.2.3", c_version=None,
             changelog="# Changelog\n\n## 1.2.3 — today\n\n- Fixed it.\n"):
        (root / "mute_profanity").mkdir()
        (root / "mute_profanity/__init__.py").write_text(f'"""App."""\n\n__version__ = "{version}"\n', encoding="utf-8")
        (root / "src/core").mkdir(parents=True)
        (root / "src/core/version.h").write_text(f'#define MUTE_VERSION "{c_version or version}"\n', encoding="utf-8")
        (root / "CHANGELOG.md").write_text(changelog, encoding="utf-8")
        return root

    def test_the_reference_package_and_the_c_programs_state_one_version(self):
        self.assertEqual(release_notes.code_version(), __version__)
        with tempfile.TemporaryDirectory() as directory:
            root = self.tree(Path(directory), c_version="1.2.4")
            with self.assertRaisesRegex(ValueError, "versions disagree"):
                release_notes.notes("v1.2.3", "someone/fork", root)
            (root / "src/core/version.h").write_text("/* no version */\n", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "does not state a version"):
                release_notes.notes("v1.2.3", "someone/fork", root)

    def test_section_is_cut_at_the_next_version(self):
        changelog = "# Changelog\n\n## 1.2.3 — today\n\n### Fixed\n\n- One.\n\n## 1.2.2\n\n- Older.\n"
        self.assertEqual(release_notes.section(changelog, "1.2.3"), "### Fixed\n\n- One.")
        self.assertEqual(release_notes.section(changelog, "1.2.2"), "- Older.")
        for missing in ("1.2", "1.2.30", "2.0.0"):
            with self.subTest(missing=missing), self.assertRaises(ValueError):
                release_notes.section(changelog, missing)
        with self.assertRaises(ValueError):
            release_notes.section("## 1.2.3\n\n## 1.2.2\n- Older.\n", "1.2.3")

    def test_notes_pin_the_installer_to_the_same_release(self):
        with tempfile.TemporaryDirectory() as directory:
            text = release_notes.notes("v1.2.3", "someone/fork", self.tree(Path(directory)))
        self.assertIn("wget -qO- https://github.com/someone/fork/releases/download/v1.2.3/install.sh "
                      "| sh -s -- --version v1.2.3", text)
        self.assertIn("Mute-Windows-x64.zip", text)
        self.assertTrue(text.rstrip().endswith("- Fixed it."))

    def test_tag_must_match_the_code_version_and_look_like_one(self):
        with tempfile.TemporaryDirectory() as directory:
            root = self.tree(Path(directory))
            for tag in ("v1.2.4", "1.2.3", "v1.2", "v1.2.3-rc1", "latest"):
                with self.subTest(tag=tag), self.assertRaises(ValueError):
                    release_notes.notes(tag, "someone/fork", root)

    def test_this_version_has_notes_and_a_wrong_tag_prints_nothing(self):
        text = release_notes.notes(f"v{__version__}")
        self.assertIn(f"/releases/download/v{__version__}/install.sh", text)
        self.assertIn("## Changes", text)
        self.assertEqual(release_notes.main(["v0.0.0"]), 1)


if __name__ == "__main__":
    unittest.main()
