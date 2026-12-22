<p align="center">
  <img src="assets/mute-profanity.svg" width="104" height="104" alt="">
</p>

<h1 align="center">Mute / Тише</h1>

<p align="center">
  <b>Catches Russian and English swear words as you type<br>
  and makes you pause before you go on.</b>
</p>

<p align="center">
  <a href="https://github.com/jamwujustyle/mute-profanity/actions/workflows/tests.yml"><img src="https://github.com/jamwujustyle/mute-profanity/actions/workflows/tests.yml/badge.svg?branch=master" alt="Tests"></a>
  <a href="https://github.com/jamwujustyle/mute-profanity/releases/latest"><img src="https://img.shields.io/github/v/release/jamwujustyle/mute-profanity?label=release&color=345f51" alt="Latest release"></a>
  <img src="https://img.shields.io/badge/platform-Ubuntu%20GNOME%20%C2%B7%20Windows-345f51" alt="Platforms: Ubuntu GNOME and Windows">
  <img src="https://img.shields.io/badge/runs-offline-345f51" alt="Runs offline">
  <a href="LICENSE"><img src="https://img.shields.io/github/license/jamwujustyle/mute-profanity?color=345f51" alt="MIT license"></a>
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="#what-it-reacts-to">What it reacts to</a> ·
  <a href="#settings">Settings</a> ·
  <a href="#terminal-commands">Commands</a> ·
  <a href="#privacy">Privacy</a> ·
  <a href="#кратко-по-русски">По-русски</a>
</p>

<p align="center">
  <img src="docs/images/demo.gif" width="100%" alt="A message box where “Ugh, the build broke again. What the fuc” is typed. The final k never arrives: the cooldown screen covers the display, with a ring counting down from 8 while the symbols # @ $ % &amp; ! fly out of it, then Watch your language, Find a better one, and three counters: 3 today, 7 in the last 7 days, clean-day record 11. When the ring runs out the message box returns, fuc is deleted and the line ends “What the heck.”">
</p>

Mute is a small guard for your own typing on Windows and Ubuntu GNOME. When you
start typing a swear word it blocks the key, removes the word where it can and
covers the screen for a few seconds. No AI, account, API key, subscription,
network connection or paid service is needed at runtime. On Linux it is three
small C programs: a 360 KB download that holds about 1 MiB of its own memory
while it waits.

## What it does

- **Stops the word while you type it.** The reaction comes before Space, Enter
  or Send. The matching key is blocked and the letters already typed are erased
  where the application allows it.
- **Makes you wait.** A cooldown covers the monitors and blocks normal mouse
  and keyboard input for **8 → 16 → 32 → 60 seconds** on quick repeats, then
  releases by itself. No key skips it.
- **Leaves ordinary text alone.** Numbers never trigger it, and neither does a
  word that is still on its way to an ordinary one: `455`, `assume` and `себя`
  pass.
- **Knows Russian and English**, with inflections, transliteration and masked
  spellings such as `sh1t` and `a$$hole`. You can add allowed words, blocked
  words and whole dictionaries for other languages.
- **Stays on your machine.** Typed text is never logged, saved or sent
  anywhere. Only the word being typed is kept in memory.
- **Shows your progress.** Reactions per day, days without one and your longest
  clean run, stored as dates and numbers only.
- **Stays small.** See [How light it is](#how-light-it-is).

## Install

You do not need this repository to use the app. Each
[release](https://github.com/jamwujustyle/mute-profanity/releases/latest) has
the downloads, and installing copies the app into your own profile.

**Ubuntu 24.04 or newer with GNOME (46 to 50)**, on x86-64 or ARM64, one line,
no sudo:

```bash
wget -qO- https://github.com/jamwujustyle/mute-profanity/releases/latest/download/install.sh | sh
```

It downloads the latest release for your processor, checks it against the
published checksum and installs it for your user in
`~/.local/share/mute-profanity`. Filtering stays **off** until you run
`profanity on` or press Start in Settings. Run the same line again to update;
`profanity uninstall` removes the app and keeps your settings and
dictionaries. Python is not needed.

| To | Run |
| --- | --- |
| install and turn the filter on at once | `wget -qO- …/install.sh \| sh -s -- --enable` |
| install one particular release | `wget -qO- …/install.sh \| sh -s -- --version v0.4.0` |
| download and verify without installing | `wget -qO- …/install.sh \| sh -s -- --dry-run` |

The programs use the GTK 3 and IBus libraries that Ubuntu GNOME already has.
If one is missing, the installer says so and changes nothing:
`sudo apt install libgtk-3-0 libibus-1.0-5 ibus`.

**Windows 10/11, 64-bit:** download `Mute-Windows-x64.zip` from the same
release page, extract it and open **Mute.exe**. It is one small program:
nothing else has to be installed, and no administrator rights are needed.

[Ubuntu GNOME](#ubuntu-gnome) and [Windows](#windows) below describe each
platform in detail.

## What it reacts to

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

You can ask what the current rules do with any word. Nothing is saved:

```console
$ profanity check assume
Allowed.
$ profanity check 455
Allowed.
$ profanity check asshole
Blocked immediately (English profanity).
$ profanity check ass
Blocked when the word ends (English profanity).
```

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

**The cooldown** is in English. On Linux the page shows a ring that empties
as the seconds run out, the swear word flying apart into `#@$%&!`, a line that
changes with every reaction, and your counters: reactions today, in the last
seven days, and your clean-day record. A quick repeat is labelled as a strike
and the ring turns from amber to red. With animations switched off in the
system settings the page stays still and only counts down. It covers the
monitors and blocks normal mouse/keyboard interaction until it expires. It releases automatically; it does
not suspend the operating system or its background work. No key dismisses it:
it ends by itself, after 60 seconds at most, and pausing the filter is a
deliberate step, the Pause button in Settings or the pause command
(`profanity pause`, on Windows `Mute.exe pause`). On Windows the page is
plainer: the heading, the seconds left and a bar that fills. OS emergency
controls remain available. After five minutes
without another match, the next penalty returns to its base duration.

## Settings

<img src="docs/images/settings.png" align="right" width="44%" alt="The settings window on Ubuntu GNOME: the app's mark beside the heading and the version, a green status line saying the filter is active, then under the headings Behavior and What to filter the switches for the filter, immediate reaction, erasing the blocked word, the pause after a swear word, longer pauses on repeats, the warning sound, Russian and English profanity and abbreviations. Everything is at its default.">

Open **Тише / Mute** from the applications menu, or run `profanity settings`.
Settings can stay closed: the input guard runs separately. The window follows
the system language, English or Russian, and **Interface language** switches
it.

- **Filter enabled** turns the guard on and off.
- **React immediately** and **Erase the blocked word** are described above.
- **Pause after a swear word** sets the base cooldown, and **Lengthen the
  pause on repeats** the escalation.
- **Warning sound** plays the system beep when the cooldown starts.
- **Russian profanity** and **English profanity** switch the built-in rules.
- **Abbreviations** (`wtf`, `stfu`, `omfg`, `нах`, `пох`, `хз` and similar)
  are off by default.
- **Allowed words** and **My blocked words** are your personal lists.
- **Progress** shows the counters and can reset them.
- **Pause length** is used by the Pause button and the pause command.
- **Check a word** shows what the current rules do with any word without
  saving it.

On Windows, words typed into Mute's own settings window are not judged, so
the two lists and the word check can be used while the filter runs.

<br clear="right">

## Your own words and dictionaries

Add a **full innocent word** to **Allowed words** if a rule ever catches it.
While input is the beginning of an explicit exception, the reaction waits.

**My blocked words** takes whole words; a word blocked this way is stopped at
its boundary. End an entry with `*` (at least three characters before it) to
block every word that starts that way: `darn*` stops `darn`, `darned` and
`darnit` as soon as `darn` is typed.

For a whole vocabulary, open **Open dictionary folder / Открыть словари** and
drop in a UTF-8 `*.txt` file, such as `es.txt`. Use one word per line:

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

## Progress counters

The guard counts its reactions per day so that Settings, the cooldown page and
`profanity stats` can show today, the last seven days, the total, the days since the last
reaction and the longest clean run. `stats.json`, beside the settings file,
holds dates and numbers only: no word, no application and no time of day.
**Count reactions** turns it off, and **Reset counters** or
`profanity stats --reset` deletes what was counted.

## Ubuntu GNOME

For Ubuntu 24.04 or newer with GNOME 46 to 50. The one-line installer above is
the usual way. To install by hand, download `Mute-Linux-x86_64.tar.gz` (or
`Mute-Linux-aarch64.tar.gz` for ARM64) from the release page and run the
command inside it:

```bash
tar -xzf Mute-Linux-x86_64.tar.gz
Mute-Linux/bin/profanity install
Mute-Linux/bin/profanity on
```

The unpacked folder is not needed afterwards.

Installation is per-user, without sudo. It replaces standard US/RU sources with
**Тише EN** and **Тише RU**, preserving source order and other layouts.
**Super+Space** still switches language. IBus starts the guard when its source
is selected, including after login. Closing Settings does not stop it.

> [!IMPORTANT]
> **Sign out and back in once** after turning the filter on for the first
> time. GNOME cannot hot-load a newly installed local extension, and the
> whole-desktop cooldown needs it.

The GNOME companion provides the **whole-desktop input grab**. The installer
stages and enables only this app's extension. It does not log you out, enable
unsafe Shell evaluation or change the global switch for other extensions. If
user extensions are disabled globally, enable this one in GNOME's Extensions
settings before relying on whole-desktop blocking.

Before the companion is loaded, filtering and the English full-screen GTK
warning still work. On Wayland that fallback cannot guarantee a global input
grab. On X11 it attempts a keyboard/pointer seat grab and releases it on expiry.
Other Linux desktop environments and GNOME versions are not currently supported
by the automatic installer.

In Settings, the top status distinguishes a saved enabled preference, a
selected guarded source, and pending GNOME desktop blocking.

### Terminal commands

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
profanity doctor         # describe the installation and the desktop, for a bug report
profanity uninstall      # remove the app; settings and dictionaries stay
```

Running `profanity` without arguments shows status. If a terminal has not picked
up the command yet, use `~/.local/bin/profanity` or open a new terminal.
`check` answers `Allowed.`, `Blocked immediately (…)` or `Blocked when the word
ends (…)` and exits with 1 for a blocked word; it saves nothing.

`off` restores ordinary US/RU sources and leaves other layouts in place.
`uninstall` does the same before it removes the app.

## Windows

For Windows 10/11, 64-bit. Download `Mute-Windows-x64.zip`, extract it and
open **Mute.exe**. Click **Start in background**, then close Settings. This
copies the program to `%LOCALAPPDATA%\Mute\application`, adds a Start-menu
shortcut and starts the filter at every sign-in. No administrator rights are
needed and nothing else is installed: `Mute.exe` is one program of about
350 KB that uses only what Windows itself has. **Stop filtering** removes the
automatic start and stops the filter.

To update, stop filtering and close the old Mute windows. Open the new download
and click **Start in background**. Your settings and dictionaries are kept.

The same file is the command line. In a terminal, in the folder of the
installed copy:

```powershell
.\Mute.exe status          # is the filter running
.\Mute.exe pause 10        # pause for ten minutes; resume ends the pause
.\Mute.exe check assume    # what the rules do with a word; saves nothing
.\Mute.exe allow scunthorpe
.\Mute.exe doctor          # what is installed and what is running
.\Mute.exe --help          # every command
```

The filter uses the keyboard and mouse hooks of Windows and the active
keyboard layout, so Russian and English work without a special input method.

> [!NOTE]
> Before every release the download is unpacked on a Windows machine at GitHub,
> where a probe types and clicks at the real program: swear words in English
> and on a Russian layout, the cooldown, the password field, every control of
> the settings window, installing and removing. That is not everyday use on a
> physical PC: a real keyboard, real applications such as browsers,
> applications running as administrator and several monitors have not been
> tried. See [Limits](#limits) and [VERIFICATION.md](VERIFICATION.md).

## How light it is

Measured on Ubuntu 26.04, x86-64, with the filter waiting for keys:

| | 0.4.0 (C) | 0.3.0 (Python) |
| --- | --- | --- |
| Download | 360 KB | 86 KB, plus the system Python it needed |
| Installed app | under 1 MB | 0.25 MB of sources, run by Python |
| Memory of its own while waiting | about 1 MiB | about 17 MiB |
| Memory counting shared system libraries | about 8 MiB | about 35 MiB |
| `profanity check assume` | about 3 ms | about 70 ms |

The input method sleeps until a key arrives: left alone for five seconds it
used no measurable processor time. The settings window is a separate program
that runs only while it is open, so the part that stays in the background
never loads GTK.

On Windows the whole app is one `Mute.exe` of about 350 KB, in a download of
about 210 KB; before 0.6.0 it was a 13.5 MB download that carried its own
Python. Measured on a Windows machine at GitHub before the release: the filter
holds about 2 MiB of its own memory while it waits, under 8 MiB counting the
system libraries it shares, and it used no measurable processor time in three
idle seconds. The settings window is the same file started in another role
and runs only while it is open.

## Privacy

To catch a word while you type it, Mute has to see every key you press, just as
a keylogger would. On Linux it does that as an IBus input method; on Windows,
through low-level keyboard and mouse hooks. Here is what it does with that
access:

- **What it reads:** key presses, to follow the word being typed. A mouse
  click, a shortcut or a change of focus ends the word. On Windows the mouse
  hook also holds back clicks while a cooldown is on screen.
- **What it skips:** private fields. On Linux, any field that an application
  marks as private or as something other than free text, such as a password,
  PIN, number, phone or email field. On Windows, the password fields of
  standard Windows controls. A password field drawn by a browser looks like
  any other field to Windows, so there it is not told apart.
- **What it keeps:** only the word being typed, in memory. It is cleared once
  the word ends. Typed text is never logged, saved or sent anywhere.
- **What it saves:** your settings, the words and dictionaries you add and,
  unless you turn them off, the daily reaction counts described above, as
  dates and numbers. No word that was typed or blocked is ever stored. The
  cooldown page gets numbers only: the seconds, the strike and the counters.
- **No network:** the app opens no network connections. Only the install line
  downloads anything: the release from this repository, checked against the
  release's `SHA256SUMS`.

**Windows warnings.** `Mute.exe` is not code-signed, so on the first launch
SmartScreen may say "Windows protected your PC": choose **More info**, then
**Run anyway**. Some antivirus programs distrust any program with a keyboard
hook. The downloads are built from this repository by GitHub Actions; to check
yours, compare `Get-FileHash Mute-Windows-x64.zip` in PowerShell with the
line in the release's `SHA256SUMS`.

Idle runtimes block in native event loops. Countdown timers exist only while a
warning is visible; settings windows have their own short-lived status refresh.

## Limits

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

## Building and checks

See [BUILDING.md](BUILDING.md) for building the Linux programs and the Windows
program, and [CHANGELOG.md](CHANGELOG.md) for what each version changed. The
repository's [VERIFICATION.md](VERIFICATION.md) records observed results and
limits; it is not required to run a release package.

```bash
make check                # the C core
make check-engine         # the input method in a private IBus session
make check-settings       # the windows in a private virtual display
make check-linux          # install, switch on, type, remove: in private folders
/usr/bin/python3 -m unittest discover -s tests -v
bash tools/test-gnome.sh
/usr/bin/python3 tools/audit.py --numbers 100000
```

Display/session integration checks use temporary buses and displays. They do
not type into your messages or change ordinary desktop input sources.
`tools/audit.py` runs a word list through the rules and prints every ordinary
word or number they would block, finished or mid-typing.

## Contributing

The most useful report is an ordinary word that got blocked, or a swear word
that got through: [open an issue](https://github.com/jamwujustyle/mute-profanity/issues/new/choose)
with what `profanity check <word>` prints. [CONTRIBUTING.md](.github/CONTRIBUTING.md)
covers code changes, and [SECURITY.md](.github/SECURITY.md) how to report a
privacy or security problem privately.

## License

[MIT](LICENSE).

## Кратко по-русски

«Тише» ловит русскую и английскую брань прямо во время набора: блокирует
клавишу, стирает начатое слово там, где приложение это позволяет, и на
несколько секунд закрывает экран. Всё работает локально, без интернета,
аккаунта и ИИ; набранный текст нигде не сохраняется.

Установка в Ubuntu GNOME — одной строкой, без sudo:

```bash
wget -qO- https://github.com/jamwujustyle/mute-profanity/releases/latest/download/install.sh | sh
```

Фильтр остаётся выключенным, пока вы не выполните `profanity on` или не
нажмёте кнопку запуска в настройках. Для Windows скачайте
`Mute-Windows-x64.zip` со страницы
[релиза](https://github.com/jamwujustyle/mute-profanity/releases/latest),
распакуйте и откройте **Mute.exe**. Программа не подписана, поэтому при
первом запуске SmartScreen может показать «Система Windows защитила ваш
компьютер»: нажмите «Подробнее», затем «Выполнить в любом случае».

Чтобы поймать слово во время набора, программа видит каждое нажатие клавиши,
как кейлоггер. Она держит в памяти только набираемое слово, пропускает поля
паролей (в Windows — только в стандартных окнах, не в браузере), ничего из
набранного не записывает и не выходит в сеть. Подробности — в разделе
[Privacy](#privacy).

Окно настроек можно закрыть: фильтр работает отдельно в фоне. По умолчанию он
реагирует сразу, без пробела и Enter, но только когда слово уже не может стать
обычным: числа (`455`), «себя» и «хулиган» проходят, а короткое слово вроде
«сука» проверяется в конце. Предупреждение — на английском, с отсчётом и
автоматическим снятием блокировки. Его нельзя закрыть клавишей: оно
снимается само, не позже чем через 60 секунд, а пауза ставится в настройках или
командой `profanity pause` (в Windows — `Mute.exe pause`). Язык окна настроек —
русский или английский, выбирается в настройках.

В GNOME один раз выйдите и войдите в сеанс после установки: это необходимо
для загрузки расширения, блокирующего ввод на всём рабочем столе. Словари можно
добавлять обычными UTF-8 файлами, по одному слову на строке.

<details>
<summary>Окно настроек на русском</summary>
<br>
<p align="center">
  <img src="docs/images/settings-ru.png" width="60%" alt="Окно настроек на русском языке: знак приложения рядом с заголовком и версией, зелёная строка состояния и под заголовками «Поведение» и «Что фильтровать» переключатели фильтра, мгновенной реакции, стирания слова, паузы, звукового сигнала, русской и английской брани и сокращений.">
</p>
</details>
