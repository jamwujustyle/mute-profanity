# Mute / Тише

A small, offline Russian/English profanity guard for Windows and Ubuntu GNOME.
No AI, account, API key, subscription, network connection, or paid service is
needed at runtime. Settings can stay closed: the input guard runs separately.

By default, a match triggers **immediately while typing**, blocks the matching
key and starts an escalating **8 → 16 → 32 → 60 second** cooldown. The warning
is in **English**. The desktop cooldown covers the monitors and blocks normal
mouse/keyboard interaction until it expires. It releases automatically; it does
not suspend the operating system or its background work.

Numbers never trigger it, and neither does a word that is still on its way to
an ordinary one: `455`, `assume` and `себя` pass, `asshole` is stopped at once,
and a bare `ass` is stopped when the word ends.

**Ctrl+Shift+F12** dismisses the cooldown and pauses filtering, for five minutes
unless you set another length. OS emergency controls remain available. After
five minutes without another match, the next penalty returns to its base
duration.

## Install

You do not need this repository to use the app. Each
[release](https://github.com/jamwujustyle/mute-profanity/releases/latest) has
the downloads, and installing copies the app into your own profile.

**Ubuntu GNOME**, one line, no sudo:

```bash
wget -qO- https://github.com/jamwujustyle/mute-profanity/releases/latest/download/install.sh | sh
```

It downloads the latest release, checks it against the published checksum and
installs it for your user in `~/.local/share/mute-profanity`. Filtering stays
**off** until you run `profanity on` or press Start in Settings. Run the same
line again to update; `profanity uninstall` removes the app and keeps your
settings and dictionaries.

| To | Run |
| --- | --- |
| install and turn the filter on at once | `wget -qO- …/install.sh \| sh -s -- --enable` |
| install one particular release | `wget -qO- …/install.sh \| sh -s -- --version v0.3.0` |
| download and verify without installing | `wget -qO- …/install.sh \| sh -s -- --dry-run` |

If the system libraries are missing, the installer names them and stops:
`sudo apt install python3-gi gir1.2-gtk-3.0 gir1.2-ibus-1.0 ibus`.

**Windows 10/11, 64-bit:** download `Mute-Windows-x64.zip` from the same
release page, extract it and open **Mute.exe**.

The sections below describe each platform in detail.

## Windows 10/11, 64-bit

Use the portable `Mute-Windows-x64.zip` build, extract it, and open **Mute.exe**.
Click **Start in background**, then close Settings. This installs the app for
your user, adds a Start-menu shortcut and enables startup at sign-in. No Python
installation or administrator rights are needed for the packaged executable.
**Stop filtering** removes automatic startup and stops the hooks.

To update, stop filtering and close the old Mute windows. Open the new download
and click **Start in background**. Your settings and dictionaries are kept.

The Windows backend uses native keyboard/mouse hooks and the active keyboard
layout. It supports Russian/English input without switching to a special input
method. The source launcher `start-windows.cmd` is also available when Python
3.14, including Tk, is installed.

Wine smoke tests do not replace testing on native Windows, elevated applications,
multiple physical monitors and different keyboard layouts. See the limitations
below and the build/verification notes.

## Ubuntu GNOME (GNOME 46 to 50)

The one-line installer above is the usual way. To install by hand, extract
`Mute-Linux.zip` and run **install-linux.sh**, which installs and turns the
filter on, or from this folder:

```bash
/usr/bin/python3 run.py install
/usr/bin/python3 run.py enable
```

Installation is per-user, without sudo. It replaces standard US/RU sources with
**Тише EN** and **Тише RU**, preserving source order and other layouts.
**Super+Space** still switches language. IBus starts the guard when its source
is selected, including after login. Closing Settings does not stop it.

The GNOME companion provides the **whole-desktop input grab**. GNOME cannot
hot-load a newly installed local extension: **sign out and back in once** after
activation. The installer stages and enables only this app's extension. It does
not log you out, enable unsafe Shell evaluation or change the global switch for
other extensions. If user extensions are disabled globally, enable this one in
GNOME's Extensions settings before relying on whole-desktop blocking.

Before the companion is loaded, filtering and the English full-screen GTK
warning still work. On Wayland that fallback cannot guarantee a global input
grab. On X11 it attempts a keyboard/pointer seat grab and releases it on expiry.
Other Linux desktop environments and GNOME versions are not currently supported
by the automatic installer.

Open **Тише / Mute** to configure it. Settings follow the system language,
English or Russian, and **Interface language** switches it. The top status
distinguishes a saved enabled preference, a selected guarded source, and
pending GNOME desktop blocking.

The installer adds these terminal commands; their output is in English:

```bash
profanity off            # stop filtering and restore ordinary US/RU sources
profanity on             # enable filtering and clear any temporary pause
profanity status         # show whether the input guard is active
profanity pause          # pause for the saved length (five minutes by default)
profanity pause 30       # pause for 30 minutes
profanity resume         # end the pause
profanity check assume   # say what the current rules do with a word
profanity allow scunthorpe    # never block these words
profanity block darn 'heck*'  # always block these; * covers every word that starts so
profanity forget darn    # remove words from both personal lists
profanity words          # list the allowed and blocked words
profanity stats          # reaction counters; --reset deletes them
profanity settings       # open Settings
```

Running `profanity` without arguments shows status. If a terminal has not picked
up the command yet, use `~/.local/bin/profanity` or open a new terminal.
`check` answers `Allowed.`, `Blocked immediately (…)` or `Blocked when the word
ends (…)` and exits with 1 for a blocked word; it saves nothing.

```bash
/usr/bin/python3 run.py settings
/usr/bin/python3 run.py doctor
/usr/bin/python3 run.py pause
/usr/bin/python3 run.py disable
/usr/bin/python3 run.py uninstall
```

`disable` restores ordinary US/RU sources and leaves other layouts in place.
Uninstall keeps your dictionaries and settings. If the system libraries are
missing, Ubuntu's packages are `python3-gi`, `gir1.2-gtk-3.0`,
`gir1.2-ibus-1.0` and `ibus`.

## Immediate feedback and exceptions

**React immediately / Мгновенная реакция** is on by default. It reacts before
Space, Enter or Send, but only to a **settled** match: the letters so far match
a rule, no further letter could change that, and they do not begin a known
ordinary word.

| Typed so far | What happens |
| --- | --- |
| `asshole`, `fuck`, `bitch`, `хуй`, `блядь` | stopped as soon as the match is certain, before the word ends |
| `ass`, `cock`, `shit`, `хер`, `хули` | waits, because `assume`, `cocktail`, `shitake`, `херсон` and `хулиган` are still possible; stopped at the word boundary if the word ends there |
| `assume`, `себя`, `соскучился`, `хулиган` | never stopped |
| `455`, `361`, `2024`, `a55`, `0xA55`, `e6` | never stopped: a number, a model name or an identifier is not a word |
| `sh1t`, `a$$hole`, `f.u.c.k` | caught like the plain spelling: digits and symbols inside a word are still read as letters |

Digits count as letters only inside a word that has at least three real letters
and more letters than digits. Shorter digit spellings such as `6ля` are
therefore not caught by the built-in rules; add one to **My blocked words** if
you want it. English rules need a Latin letter and Russian rules need a
Cyrillic one, so a Russian word is never judged by how it would look in Latin
letters.

Ordinary Linux keystrokes pass straight to the application; the guard does not
hold them as unfinished IME input. Native search, autocomplete, editing and
Enter keep their normal key flow.

**Erase the blocked word / Стирать заблокированное слово** is on by default.
On Windows the guard removes the word it tracked in the focused control. On
Linux it removes the word only when the application reports the text around
the cursor and that text ends with exactly what was typed, with nothing
selected; otherwise the letters stay and you correct them yourself. Nothing is
ever deleted from a field whose contents cannot be confirmed.

Turning immediate mode off waits for the word boundary every time. A mouse
click also ends the word on Windows, so a Send button does not bypass the
check there. Paste, application-generated completion and editing existing text
have separate limits.

Add a **full innocent word** to Allowed words if a rule ever catches it. While
input is the beginning of an explicit exception, the reaction waits.

**My blocked words** takes whole words; a word blocked this way is stopped at
its boundary. End an entry with `*` (at least three characters before it) to
block every word that starts that way: `darn*` stops `darn`, `darned` and
`darnit` as soon as `darn` is typed.

**Abbreviations** (`wtf`, `stfu`, `omfg`, `нах`, `пох`, `хз` and similar) are
off by default; turn them on in Settings.

Settings also control the base cooldown, escalation, warning sound, Russian and
English rules, the pause length used by the Pause button and Ctrl+Shift+F12,
and the interface language. **Check a word** shows what the current rules do
with any word without saving it. On Windows, pause filtering before entering
prohibited vocabulary in the Settings editors or the word check.

## Progress counters

The guard counts its reactions per day so that Settings and `profanity stats`
can show today, the last seven days, the total, the days since the last
reaction and the longest clean run. `stats.json`, beside the settings file,
holds dates and numbers only: no word, no application and no time of day.
**Count reactions** turns it off, and **Reset counters** or
`profanity stats --reset` deletes what was counted.

## Extensible dictionaries

Open **Open dictionary folder / Открыть словари** and drop in a UTF-8 `*.txt`
file, such as `es.txt`. Use one word per line:

```text
# Invented examples, not a required vocabulary
exampleword
examplestem*
```

- A plain entry matches a whole word, ignoring case.
- A trailing `*` explicitly enables prefix matching; at least three characters
  must precede it. Avoid broad stems that also start innocent words.
- Blank lines and full-line `#` comments are ignored. Phrases and regular
  expressions are not supported.
- Unicode normalization/case folding preserves accents. A new word list does
  not automatically gain language-specific inflection or transliteration rules.
- Limits: 1 MiB/file, 50,000 entries total, 128 characters/word. Symlinks and
  unsuitable files are skipped; diagnostics identify files/lines, not typed text.
- Explicit allowed words take priority. Built-in RU/EN language toggles do not
  disable an independently added dictionary.

Linux watches dictionary changes. Windows refreshes them during typing and on
settings updates; it does no idle polling. Default folders are:

- Linux: `~/.config/mute-profanity/wordlists/`
- Windows: `%LOCALAPPDATA%\Mute\wordlists\`

`XDG_CONFIG_HOME` overrides the configuration root when explicitly set.
Dictionaries are checked independently of the filename's language label. Adding
words needs no code changes. On Linux, adding a keyboard layout other than
US/RU also needs an IBus engine descriptor; vocabulary and keyboard layout are
separate concerns.

## Coverage and privacy

There is **no measured 99% detection guarantee**. Built-in rules cover common
Russian roots/inflections, English profanity/compounds, transliteration and some
confusables, repeats and masked spellings. They cannot understand context or
intent. False positives and misses are possible, especially in immediate mode.

Linux filtering requires an IBus-compatible application and a selected guarded
source. Clipboard input, voice input, other sources, games without IBus and
editing already committed text can bypass it. Space-separated spelling is not
guaranteed to be caught. Declared URL, email, terminal, numeric, name and private
fields bypass detection. The GNOME companion marks only overview search as
private input so launching an application remains native. Ordinary chat/editor
fields stay guarded. Applications that omit field metadata cannot receive that
field-specific exemption, but safe keys still pass through normally.

The Linux guard tracks typed keys rather than the full field. To erase a
blocked word it compares the text the application reports around the cursor
with the word it tracked, in memory, and keeps neither. It does not guarantee
recognition across focus changes, edits, application transformations or a
resumed attempt after cooldown. Password privacy also depends on the
application reporting its field correctly.

Windows suppresses the matching key and removes only a known, contiguous prefix
in the same focused control. Focus changes, mouse editing, shortcuts, uncertain
translations and IME input invalidate that tracking. Paste, application text
transformations and elevated/protected applications are not guaranteed to be
covered. Native Win32 password Edit controls are bypassed; browser/custom
password fields cannot reliably be identified through these hooks. Pause the
guard for sensitive fields whose behavior has not been verified.

Typed text is never logged, saved or transmitted. Only the current bounded word
is retained and cleared after checking/reset. Saved files contain your settings,
explicitly added vocabulary and, unless you turn them off, the daily reaction
counts described above. No word that was typed or blocked is ever stored.
Idle runtimes block in native event loops. Countdown timers exist only while a
warning is visible; settings windows have their own short-lived status refresh.

## Building and checks

See [BUILDING.md](BUILDING.md) for Windows executable and Linux ZIP packaging.
The repository's [VERIFICATION.md](VERIFICATION.md) records observed results and
limits; it is not required to run a release package.

```bash
/usr/bin/python3 -m unittest discover -s tests -v
bash tools/test-ibus.sh
bash tools/test-ui.sh
bash tools/test-gnome.sh
/usr/bin/python3 tools/audit.py --numbers 100000
/usr/bin/python3 tools/benchmark.py
/usr/bin/python3 tools/measure-idle.py
```

Display/session integration checks use temporary buses and displays. They do
not type into your messages or change ordinary desktop input sources.
`tools/audit.py` runs a word list through the rules and prints every ordinary
word or number they would block, finished or mid-typing.

## Кратко по-русски

Окно настроек можно закрыть: фильтр работает отдельно в фоне. По умолчанию он
реагирует сразу, без пробела и Enter, но только когда слово уже не может стать
обычным: числа (`455`), «себя» и «хулиган» проходят, а короткое слово вроде
«сука» проверяется в конце. Предупреждение — на английском, с отсчётом и
автоматическим снятием блокировки. Ctrl+Shift+F12 закрывает предупреждение и
ставит фильтр на паузу (по умолчанию на пять минут). Язык окна настроек —
русский или английский, выбирается в настройках.

В GNOME один раз выйдите и войдите в сеанс после установки: это необходимо
для загрузки расширения, блокирующего ввод на всём рабочем столе. Словари можно
добавлять обычными UTF-8 файлами, по одному слову на строке.
