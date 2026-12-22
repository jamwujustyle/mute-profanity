import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent.parent


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


prepare_release = load("prepare_release", "tools/prepare-release.py")
release_notes = load("release_notes", "tools/release-notes.py")

CHANGELOG = """# Changelog

## 1.2.3 — 1 May 2026

- Older.
"""
# Git without the user's own configuration, hooks or signing.
GIT_ENV = {**os.environ, "GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_NOSYSTEM": "1",
           "GIT_AUTHOR_NAME": "Test", "GIT_AUTHOR_EMAIL": "test@example.invalid",
           "GIT_COMMITTER_NAME": "Test", "GIT_COMMITTER_EMAIL": "test@example.invalid"}


class RulesTests(unittest.TestCase):
    def test_documentation_tests_and_check_tools_alone_are_no_release(self):
        for path in ("README.md", "docs/images/settings.png", "tests/test_policy.py", ".github/workflows/tests.yml",
                     "tools/test-ui.sh", "tools/release-notes.py", "tools/prepare-release.py", "BUILDING.md"):
            with self.subTest(path=path):
                self.assertFalse(prepare_release.releasable(path))
        for path in ("src/linux/settings.c", "assets/gnome-extension/extension.js", "mute_profanity/detector.py",
                     "install.sh", "Makefile", "src/windows/guard.c", "LICENSE", "tools/package-windows.py",
                     "tools/package-linux.py"):
            with self.subTest(path=path):
                self.assertTrue(prepare_release.releasable(path))

    def test_new_features_raise_the_minor_number_and_fixes_the_patch(self):
        bump = prepare_release.next_version
        self.assertEqual(bump((0, 4, 0), "### Changed\n\n- New page."), (0, 5, 0))
        self.assertEqual(bump((0, 4, 2), "### Added\n\n- A."), (0, 5, 0))
        self.assertEqual(bump((0, 4, 2), "### Removed\n\n- A key."), (0, 5, 0))
        self.assertEqual(bump((0, 4, 0), "### Fixed\n\n- A word."), (0, 4, 1))
        self.assertEqual(bump((0, 4, 0), "### For contributors\n\n- Checks."), (0, 4, 1))
        self.assertEqual(bump((0, 4, 0), "- Merged title (#3)"), (0, 4, 1))
        self.assertEqual(bump((0, 4, 0), "- Text that says ### Changed inline"), (0, 4, 1))

    def test_unreleased_section_becomes_the_version(self):
        changelog = "# Changelog\n\n## Unreleased\n\n### Fixed\n\n- One.\n\n" + CHANGELOG.split("\n\n", 1)[1]
        rolled = prepare_release.roll(changelog, "1.2.4", "2 May 2026", [])
        self.assertTrue(rolled.startswith("# Changelog\n\n## 1.2.4 — 2 May 2026\n\n### Fixed\n\n- One.\n\n## 1.2.3"))
        self.assertNotIn("Unreleased", rolled)
        self.assertEqual(release_notes.section(rolled, "1.2.4"), "### Fixed\n\n- One.")

    def test_merged_pull_requests_fill_a_missing_or_empty_section(self):
        log = ("Merge pull request #7 from someone/fix-word\x1fKeep assume ordinary\n\nDetails.\n\x1e"
               "Merge branch 'master' into topic\x1f\x1e"
               "Fix a typo in the installer\x1f\x1e")
        entries = prepare_release.merged_titles(log)
        self.assertEqual(entries, ["- Keep assume ordinary (#7)", "- Fix a typo in the installer"])
        for changelog in (CHANGELOG, CHANGELOG.replace("# Changelog\n", "# Changelog\n\n## Unreleased\n")):
            with self.subTest(changelog=changelog):
                rolled = prepare_release.roll(changelog, "1.2.4", "2 May 2026", entries)
                self.assertEqual(release_notes.section(rolled, "1.2.4"),
                                 "- Keep assume ordinary (#7)\n- Fix a typo in the installer")
                self.assertEqual(release_notes.section(rolled, "1.2.3"), "- Older.")
                self.assertNotIn("Unreleased", rolled)


class RepositoryTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.write("mute_profanity/__init__.py", '"""App."""\n\n__version__ = "1.2.3"\n')
        self.write("src/core/version.h", '#define MUTE_VERSION "1.2.3"\n#define MUTE_VERSION_NUMBERS 1,2,3,0\n')
        self.write("src/core/detector.c", "int rule;\n")
        self.write("CHANGELOG.md", CHANGELOG)
        self.git("init", "-q", "-b", "master")
        self.commit("Release 1.2.3")
        self.git("tag", "v1.2.3")

    def write(self, name, content):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")

    def git(self, *arguments):
        return subprocess.run(["git", *arguments], cwd=self.root, env=GIT_ENV, check=True,
                              capture_output=True, text=True).stdout

    def commit(self, message):
        self.git("add", "-A")
        self.git("commit", "-q", "--no-gpg-sign", "-m", message)

    def prepare(self):
        environment = os.environ.copy()
        os.environ.update(GIT_ENV)
        try:
            return prepare_release.prepare(self.root, "2 May 2026")
        finally:
            os.environ.clear()
            os.environ.update(environment)

    def unreleased(self, body):
        self.write("CHANGELOG.md", CHANGELOG.replace("# Changelog\n", f"# Changelog\n\n## Unreleased\n\n{body}\n"))

    def test_documentation_and_tests_alone_release_nothing(self):
        self.write("README.md", "New words.\n")
        self.write("tests/test_rule.py", "pass\n")
        self.unreleased("### For contributors\n\n- A check.")
        self.commit("Docs and checks")
        self.assertIsNone(self.prepare())
        self.assertEqual(self.git("status", "--porcelain"), "")

    def test_a_fix_is_a_patch_release_with_every_version_statement_moved(self):
        self.write("src/core/detector.c", "int rule = 1;\n")
        self.unreleased("### Fixed\n\n- A word.")
        self.commit("Fix a word")
        self.assertEqual(self.prepare(), "1.2.4")
        header = (self.root / "src/core/version.h").read_text()
        self.assertIn('#define MUTE_VERSION "1.2.4"', header)
        self.assertIn("#define MUTE_VERSION_NUMBERS 1,2,4,0", header)
        notes = release_notes.notes("v1.2.4", "someone/fork", self.root)
        self.assertTrue(notes.rstrip().endswith("### Fixed\n\n- A word."))

    def test_a_change_is_a_minor_release(self):
        self.write("src/core/detector.c", "int rule = 2;\n")
        self.unreleased("### Changed\n\n- A new page.")
        self.commit("New page")
        self.assertEqual(self.prepare(), "1.3.0")
        self.assertIn("## 1.3.0 — 2 May 2026", (self.root / "CHANGELOG.md").read_text())

    def test_without_a_changelog_entry_the_merged_titles_describe_it(self):
        self.git("checkout", "-q", "-b", "topic")
        self.write("src/core/detector.c", "int rule = 3;\n")
        self.commit("Keep assume ordinary")
        self.git("checkout", "-q", "master")
        self.git("merge", "-q", "--no-ff", "--no-gpg-sign", "topic", "-m",
                 "Merge pull request #9 from someone/topic\n\nKeep assume ordinary")
        self.assertEqual(self.prepare(), "1.2.4")
        notes = release_notes.notes("v1.2.4", "someone/fork", self.root)
        self.assertTrue(notes.rstrip().endswith("- Keep assume ordinary (#9)"))

    def test_the_version_follows_the_newest_tag_even_on_another_branch(self):
        self.git("tag", "v1.4.0")
        self.write("src/core/detector.c", "int rule = 4;\n")
        self.unreleased("### Fixed\n\n- A word.")
        self.commit("Fix a word")
        self.assertEqual(self.prepare(), "1.4.1")

    def test_a_version_set_by_hand_is_released_as_it_stands(self):
        self.write("mute_profanity/__init__.py", '"""App."""\n\n__version__ = "2.0.0"\n')
        self.write("src/core/version.h", '#define MUTE_VERSION "2.0.0"\n#define MUTE_VERSION_NUMBERS 2,0,0,0\n')
        self.write("CHANGELOG.md", CHANGELOG.replace("# Changelog\n", "# Changelog\n\n## 2.0.0 — 2 May 2026\n\n- Big.\n"))
        self.commit("Version 2")
        changelog = (self.root / "CHANGELOG.md").read_text()
        self.assertEqual(self.prepare(), "2.0.0")
        self.assertEqual((self.root / "CHANGELOG.md").read_text(), changelog)


class WorkflowTests(unittest.TestCase):
    def test_releases_follow_the_tests_workflow_by_its_name(self):
        tests = (ROOT / ".github/workflows/tests.yml").read_text(encoding="utf-8")
        release = (ROOT / ".github/workflows/release.yml").read_text(encoding="utf-8")
        name = re.search(r"^name: (.+)$", tests, re.MULTILINE).group(1).strip()
        self.assertIn(f"workflows: [{name}]", release)
        self.assertIn("tools/prepare-release.py", release)


if __name__ == "__main__":
    unittest.main()
