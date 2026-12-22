"""The key-handling policy of the Windows guard, as the reference for the C one.

The Windows app is the C program in ``src/windows``; ``controller.c`` there is
this policy. ``make compare`` feeds both the same keys, focus changes, mouse
presses and clock and requires the same decisions, so this file stays the
plain statement of what the guard decides. It knows nothing about Windows.

A low-level hook sees keys already on their way to an application. The policy
suppresses the key that completes a blocked word and names how much of the
tracked, contiguous prefix to remove from the same window, control and
keyboard layout. Mouse activity, shortcuts, navigation, dead keys and
uncertain translations end that tracking.
"""

from __future__ import annotations

from dataclasses import dataclass
import time
import unicodedata

from . import config
from .core import Cooldown, Matcher, MAX_COMPOSITION


@dataclass(frozen=True, slots=True)
class KeyEvent:
    """One key; focus is an opaque native foreground/control/layout token."""

    text: str = ""
    key: str = "text"
    focus: object = None
    down: bool = True
    shortcut: bool = False
    injected: bool = False
    private: bool = False
    can_erase: bool = True
    emergency: bool = False


@dataclass(frozen=True, slots=True)
class Decision:
    suppress: bool = False
    erase: int = 0
    seconds: int = 0
    pause: bool = False
    reload: bool = False


class Controller:
    """Bounded policy for keys forwarded to an ordinary text field.

    While a word is being typed only a settled match reacts: one that no
    further letter could turn into an ordinary word. Anything else is judged
    when the word ends, at a boundary key or a mouse press.

    ``erase`` counts only previously forwarded, single BMP characters of the
    offending word; the matching current key has not been forwarded. Native
    code rechecks focus immediately before sending these Backspaces. A
    focus/mouse/edit reset forfeits deletion rather than risking text from
    an earlier context.
    """

    def __init__(self, settings=None, matcher=None, cooldown=None):
        settings = settings or config.Settings()
        self._rules = (settings, matcher or Matcher(settings))
        self.cooldown = cooldown or Cooldown()
        self.local_pause_until = 0.0
        self.text = ""
        self.focus = None
        self.erasable = True
        self.suspended = False

    @property
    def settings(self):
        return self._rules[0]

    def update_rules(self, settings, matcher, *, explicit_refresh=False):
        # One immutable-pair assignment; the hook never waits for a disk worker.
        self._rules = (settings, matcher)
        # Only an external settings command acknowledges a deliberate Resume.
        # Ordinary word-triggered reloads must preserve an emergency pause when
        # saving it to disk failed and the on-disk config is still unpaused.
        if explicit_refresh and settings.paused_until <= time.time():
            self.local_pause_until = 0.0
        if not settings.enabled or settings.paused_until > time.time():
            self.cooldown.cancel()

    def reset(self):
        self.text = ""
        self.focus = None
        self.erasable = True
        self.suspended = False

    def active(self, wall_time=None):
        wall_time = time.time() if wall_time is None else wall_time
        settings = self.settings
        return (settings.enabled and settings.paused_until <= wall_time
                and self.local_pause_until <= wall_time)

    def blocking(self, now=None, wall_time=None):
        return self.active(wall_time) and self.cooldown.remaining(now) > 0

    def _reject(self, event, settings, now, judged, *, withheld=0, trailing=0):
        """Start the cooldown and say how much of the field to erase.

        ``judged`` is the matching run. Its last ``withheld`` characters were
        never forwarded; ``trailing`` forwarded characters follow it.
        """
        erase = 0
        if (settings.erase_blocked and self.erasable and event.can_erase and not event.shortcut
                and self.focus == event.focus):
            erase = max(0, self._rules[1].offending_length(judged) - withheld) + trailing
        seconds = self.cooldown.hit(settings, now)
        self.reset()
        return Decision(True, erase, seconds, reload=True)

    def pointer(self, focus=None, *, can_erase=True, now=None, wall_time=None) -> Decision:
        """A mouse press ends the word as a boundary key does.

        It may be a Send button, so an unsafe word is rejected before the
        press reaches the application. A safe press only ends the tracking.
        """
        if self.blocking(now, wall_time):
            self.reset()
            return Decision(suppress=True)
        settings, matcher = self._rules
        if self.text and self.active(wall_time) and matcher.detect(self.text):
            return self._reject(KeyEvent(key="boundary", focus=focus, can_erase=can_erase),
                                settings, now, self.text)
        self.reset()
        return Decision()

    def process(self, event: KeyEvent, *, now=None, wall_time=None) -> Decision:
        wall_time = time.time() if wall_time is None else wall_time
        if event.emergency and event.down:
            self.local_pause_until = wall_time + self.settings.pause_minutes * 60
            self.cooldown.cancel()
            self.reset()
            return Decision(suppress=True, pause=True)
        if not event.down:
            return Decision()
        if self.blocking(now, wall_time):
            self.reset()
            return Decision(suppress=True, reload=True)
        if not self.active(wall_time) or event.private or event.injected:
            self.reset()
            return Decision(reload=not event.private and not event.injected)
        if event.focus != self.focus:
            self.reset()
            self.focus = event.focus
        if event.key == "modifier":
            return Decision()
        settings, matcher = self._rules
        # Modifier presses alone do not move the caret. Preserve the tracked
        # word until the actual shortcut so Ctrl+Enter cannot bypass checking.
        if event.key == "boundary" or (event.text and event.text.isspace()):
            if self.text and matcher.detect(self.text):
                return self._reject(event, settings, now, self.text)
            self.reset()
            return Decision(reload=True)
        if event.shortcut:
            self.reset()
            return Decision(reload=True)
        if event.key == "backspace":
            if self.text:
                candidate = self.text[:-1]
                if settings.instant_trigger and matcher.typing(candidate):
                    # The physical Backspace is withheld. Erase the offending
                    # word and the character this Backspace would have removed.
                    return self._reject(event, settings, now, candidate, trailing=1)
                self.text = candidate
            return Decision()
        if event.key in {"navigation", "dead", "unknown"}:
            self.reset()
            return Decision(reload=True)
        # A single BMP, non-combining character has a predictable Backspace
        # unit in ordinary Windows text controls. Everything else invalidates
        # deletion tracking (including ligatures and surrogate pairs).
        if (len(event.text) != 1 or ord(event.text) > 0xFFFF
                or unicodedata.category(event.text)[0] in "CMZ"):
            self.reset()
            return Decision()
        if self.suspended:
            return Decision()
        if len(self.text) >= MAX_COMPOSITION:
            self.text = ""
            self.erasable = False
            self.suspended = True
            return Decision()
        was_empty = not self.text
        candidate = self.text + event.text
        if settings.instant_trigger and matcher.typing(candidate):
            return self._reject(event, settings, now, candidate, withheld=1)
        self.text = candidate
        self.focus = event.focus
        self.erasable = self.erasable and event.can_erase and event.focus is not None
        return Decision(reload=was_empty)
