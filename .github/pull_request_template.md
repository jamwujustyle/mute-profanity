## What changes


## How it was checked

- [ ] `/usr/bin/python3 -m unittest discover -s tests`
- [ ] The runner for the part I touched (`tools/test-ibus.sh`, `tools/test-ui.sh`, `tools/test-gnome.sh`), or none applies
- [ ] `tools/audit.py` against an ordinary word list, if a detection rule changed
- [ ] `CHANGELOG.md`, if a user would notice the change
