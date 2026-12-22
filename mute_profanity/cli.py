"""English command-line controls, independent of the settings window."""

from dataclasses import replace
import sys
import time

from . import config, stats
from .core import Matcher, judge
from .i18n import Texts
from .words import MAX_WORDS, WordError, cleaned
from .wordlists import WordLists


def _notify_backend() -> None:
    """Linux watches the settings file; the Windows guard needs a nudge."""
    if sys.platform == "win32":
        from .windows import refresh
        refresh()


def switch(enabled: bool) -> int:
    config.save(replace(config.load(), enabled=enabled, paused_until=0))
    if sys.platform == "win32":
        from .windows_app import main
    else:
        from .gnome_modal import try_hide
        from .desktop import main
        if not enabled:
            try_hide()
    result = main("enable" if enabled else "disable")
    if result == 0:
        print(f"Profanity filter: {'on' if enabled else 'off'}")
    return result


def status() -> int:
    settings = config.load()
    if not settings.enabled:
        print("Profanity filter: off")
        return 0
    if settings.paused_until > time.time():
        until = time.strftime("%H:%M", time.localtime(settings.paused_until))
        print(f"Profanity filter: paused until {until}")
        return 0
    if sys.platform == "win32":
        from .windows import is_ready
        ready = is_ready()
    else:
        from .desktop import status as desktop_status
        state = desktop_status()
        if state.code == "unavailable":
            print("Profanity filter: unavailable (desktop input service is not ready)")
            return 1
        ready = state.ready
    print("Profanity filter: on" if ready else
          "Profanity filter: off (background input guard is not active)")
    return 0


def pause(arguments=()) -> int:
    settings = config.load()
    minutes = settings.pause_minutes
    if arguments:
        try:
            minutes = int(arguments[0])
        except ValueError:
            minutes = 0
        if len(arguments) > 1 or not 1 <= minutes <= 1440:
            print("Usage: profanity pause [MINUTES], from 1 to 1440.", file=sys.stderr)
            return 2
    config.save(replace(settings, paused_until=time.time() + minutes * 60))
    if sys.platform == "win32":
        _notify_backend()
    else:
        from .gnome_modal import try_hide
        try_hide()
    print(f"Profanity filter: paused for {minutes} {'minute' if minutes == 1 else 'minutes'}")
    return 0


def resume() -> int:
    settings = config.load()
    config.save(replace(settings, paused_until=0))
    _notify_backend()
    print("Profanity filter: pause ended" if settings.enabled else
          "Profanity filter: pause ended; the filter itself is off")
    return 0


def check(arguments) -> int:
    """Say what the current rules would do with a word. Nothing is saved."""
    text = " ".join(arguments).strip()
    if not text:
        print("Usage: profanity check WORD", file=sys.stderr)
        return 2
    settings = config.load()
    lists = WordLists(config.wordlist_dir())
    lists.reload()
    verdict = judge(Matcher(settings, lists), settings, text)
    if verdict.match is None:
        print("Allowed.")
        return 0
    when = "immediately" if verdict.immediate else "when the word ends"
    print(f"Blocked {when} ({Texts('en').rule(verdict.match)}).")
    return 1


def edit_words(action: str, arguments) -> int:
    """allow, block or forget words in the two personal lists."""
    english = Texts("en")
    try:
        words = cleaned(arguments, blocked=action != "allow")
    except WordError as error:
        print(f"{english.word_error(error)} Usage: profanity {action} WORD...", file=sys.stderr)
        return 2
    if not words:
        print(f"Usage: profanity {action} WORD...", file=sys.stderr)
        return 2
    settings = config.load()
    allowed = [word for word in settings.allow_words if word.casefold() not in words]
    blocked = [word for word in settings.extra_words if word.casefold() not in words]
    if action == "allow":
        allowed += words
    elif action == "block":
        blocked += words
    if len(allowed) > MAX_WORDS or len(blocked) > MAX_WORDS:
        print(english("word_too_many"), file=sys.stderr)
        return 1
    config.save(replace(settings, allow_words=allowed, extra_words=blocked))
    _notify_backend()
    listed = ", ".join(words)
    print({"allow": f"Allowed: {listed}", "block": f"Blocked: {listed}",
           "forget": f"Removed from both lists: {listed}"}[action])
    return 0


def words() -> int:
    settings = config.load()
    print("Allowed words: " + (", ".join(settings.allow_words) or "none"))
    print("Blocked words: " + (", ".join(settings.extra_words) or "none"))
    return 0


def _days(count: int) -> str:
    return f"{count} {'day' if count == 1 else 'days'}"


def statistics(reset: bool = False) -> int:
    counting = config.load().track_stats
    if reset:
        stats.reset(restart=counting)
        print("Counters were reset.")
        return 0
    if not counting:
        print("Counting is turned off in Settings.")
    summary = stats.summary()
    if summary.since is None:
        print("No reactions have been counted yet.")
        return 0
    print(f"Reactions today: {summary.today}")
    print(f"Last 7 days: {summary.week}")
    print(f"Total since {summary.since}: {summary.total}")
    print(f"Days without a reaction: {summary.clean_days}")
    print(f"Longest clean run: {_days(summary.best_clean_days)}")
    return 0
