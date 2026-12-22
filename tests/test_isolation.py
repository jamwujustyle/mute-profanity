"""The ordinary checks must never touch the real settings folder.

They run once more here with the home folder and every configuration variable
pointed at an empty temporary folder; anything a test writes outside its own
temporary directory lands there and fails this check.
"""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

_CHILD = "MUTE_ISOLATION_CHILD"


@unittest.skipIf(os.environ.get(_CHILD) == "1", "Already running inside the isolation check")
class HomeIsolationTests(unittest.TestCase):
    def test_ordinary_checks_leave_the_home_folder_empty(self):
        tests = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="mute-isolation-") as home:
            environment = {key: value for key, value in os.environ.items()
                           if key not in ("XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME")}
            environment.update({_CHILD: "1", "HOME": home, "USERPROFILE": home,
                                "LOCALAPPDATA": str(Path(home, "AppData", "Local")),
                                "APPDATA": str(Path(home, "AppData", "Roaming"))})
            result = subprocess.run(
                [sys.executable, "-m", "unittest", "discover", "-s", str(tests)],
                cwd=tests.parent, env=environment, capture_output=True, text=True, timeout=300)
            written = sorted(str(path.relative_to(home)) for path in Path(home).rglob("*") if path.is_file())
        self.assertEqual(result.returncode, 0, result.stderr[-4000:])
        self.assertEqual(written, [], "A test wrote into the home folder instead of a temporary one")


if __name__ == "__main__":
    unittest.main()
