## What changes


## How it was checked

- [ ] `make check` and `/usr/bin/python3 -m unittest discover -s tests`
- [ ] The check for the part I touched (`make check-engine`, `make check-settings`, `make check-linux`, `tools/test-gnome.sh`), or none applies
- [ ] `tools/audit.py` against an ordinary word list, if a detection rule changed
- [ ] `CHANGELOG.md`, if a user would notice the change
