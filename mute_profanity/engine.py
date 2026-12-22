"""Transparent IBus key guard. Safe keys keep their native application flow."""

from dataclasses import replace
import math
import signal
import sys
import time
import unicodedata

import gi
gi.require_version("IBus", "1.0")
from gi.repository import Gio, GLib, GObject, IBus

from . import config, stats
from .core import Composition, Cooldown, Matcher
from .compose import Composer, is_compose_start
from .wordlists import WordLists
from .launch import command
from .gnome_modal import try_show, try_hide

ENGINES = ("mute-en", "mute-ru")
BUS_NAME = "org.freedesktop.IBus.MuteProfanity"
SHORTCUT_MASK = int(IBus.ModifierType.CONTROL_MASK | IBus.ModifierType.MOD1_MASK |
                    IBus.ModifierType.MOD4_MASK | IBus.ModifierType.SUPER_MASK |
                    IBus.ModifierType.HYPER_MASK | IBus.ModifierType.META_MASK)
RELEASE_MASK = int(IBus.ModifierType.RELEASE_MASK)
SURROUNDING_TEXT = int(IBus.Capabilite.SURROUNDING_TEXT)
# The cached report of the text around the cursor may predate the last key.
# Look again after these delays, then give up and leave the field alone.
ERASE_RECHECK_MS = (60, 180, 400)
MODIFIER_KEYS = {IBus.KEY_Shift_L, IBus.KEY_Shift_R, IBus.KEY_Control_L, IBus.KEY_Control_R,
                 IBus.KEY_Alt_L, IBus.KEY_Alt_R, IBus.KEY_Super_L, IBus.KEY_Super_R,
                 IBus.KEY_Meta_L, IBus.KEY_Meta_R, IBus.KEY_Caps_Lock,
                 IBus.KEY_Num_Lock, IBus.KEY_ISO_Level3_Shift}


class Runtime:
    def __init__(self, *, popup=True):
        self.settings = config.load()
        self.lists = WordLists(config.wordlist_dir())
        self.lists.reload()
        self.matcher = Matcher(self.settings, self.lists)
        self.cooldown = Cooldown()
        self.engines = set()
        self.popup = popup
        self.popup_pid = None
        self.reload_pending = False
        self.monitors = []
        for directory in (config.config_dir(), config.wordlist_dir()):
            directory.mkdir(parents=True, exist_ok=True, mode=0o700)
            monitor = Gio.File.new_for_path(str(directory)).monitor_directory(
                Gio.FileMonitorFlags.NONE, None)
            monitor.connect("changed", self._changed)
            self.monitors.append(monitor)
        if self.settings.track_stats:
            try:
                stats.start()
            except OSError:
                pass

    def _changed(self, _monitor=None, file=None, *_args):
        # The counters live beside the settings but change no rule.
        name = file.get_basename() if file is not None else ""
        if name == stats.FILE_NAME or (name or "").startswith(stats.TEMPORARY_PREFIX):
            return
        if not self.reload_pending:
            self.reload_pending = True
            GLib.idle_add(self.reload)

    def reload(self):
        self.reload_pending = False
        self.settings = config.load()
        self.lists.reload()
        self.matcher = Matcher(self.settings, self.lists)
        if not self.settings.enabled or self.settings.paused_until > time.time():
            self.cooldown.cancel()
            try_hide()
        for engine in tuple(self.engines):
            engine.composition.settings = self.settings
            engine.composition.matcher = self.matcher
        return GLib.SOURCE_REMOVE

    def active(self):
        return self.settings.enabled and self.settings.paused_until <= time.time()

    def pause(self):
        self.cooldown.cancel()
        try_hide()
        minutes = self.settings.pause_minutes
        self.settings = replace(self.settings, paused_until=time.time() + minutes * 60)
        try:
            config.save(self.settings)
        except OSError:
            # The emergency shortcut must work even with a full/read-only disk.
            pass
        message = f"Filter paused for {minutes} {'minute' if minutes == 1 else 'minutes'}."
        for engine in tuple(self.engines):
            engine.forget()
            engine.update_auxiliary_text(IBus.Text.new_from_string(message), True)

    def intervene(self, seconds):
        if self.settings.track_stats:
            try:
                stats.record()
            except OSError:
                # Counting is optional; a full disk must not weaken the reaction.
                pass
        if self.popup and try_show(seconds):
            return
        if not self.popup or self.popup_pid is not None:
            return
        try:
            pid, *_ = GLib.spawn_async(
                command("--intervention", str(seconds)),
                flags=GLib.SpawnFlags.DO_NOT_REAP_CHILD |
                      GLib.SpawnFlags.STDOUT_TO_DEV_NULL | GLib.SpawnFlags.STDERR_TO_DEV_NULL)
            self.popup_pid = pid
            GLib.child_watch_add(GLib.PRIORITY_DEFAULT, pid, self._popup_closed)
        except GLib.Error:
            # IBus auxiliary feedback still works without a graphical dialog.
            pass

    def _popup_closed(self, pid, _status):
        GLib.spawn_close_pid(pid)
        self.popup_pid = None


class MuteEngine(IBus.Engine):
    __gtype_name__ = "MuteProfanityEngine"

    def __init__(self, runtime, **kwargs):
        super().__init__(**kwargs)
        self.runtime = runtime
        self.composition = Composition(runtime.matcher, runtime.settings, runtime.cooldown)
        self.private = False
        self.capabilities = 0
        self.composer = None
        self.tick_id = 0
        self.erase_pending = None
        self.erase_timer = 0
        runtime.engines.add(self)

    def reset_compose(self):
        if self.composer is not None:
            self.composer.reset()

    def forget(self):
        """Drop everything known about the field: the word, Compose state, a pending erase."""
        self.composition.clear()
        self._cancel_erase()
        self.reset_compose()

    def _cancel_erase(self):
        self.erase_pending = None
        if self.erase_timer:
            GLib.source_remove(self.erase_timer)
            self.erase_timer = 0

    def after_edit(self, swallowed=0, erase=True):
        """React at once, but only to a word no further letter could make innocent."""
        if self.runtime.settings.instant_trigger and self.runtime.matcher.typing(self.composition.text):
            return self.finish(swallowed, erase)
        return False

    def _watch_surrounding(self):
        # Ask the application to report the text around the cursor. It is used
        # for one comparison when a word is blocked, and never kept or logged.
        if (self.runtime.settings.erase_blocked and not self.private
                and self.capabilities & SURROUNDING_TEXT):
            self.get_surrounding_text()

    def _erase(self, text, swallowed):
        """Remove the blocked word where the application confirms it is there.

        ``text`` is the tracked run; its last ``swallowed`` characters belong
        to the key being withheld and never reached the application.
        """
        self._cancel_erase()
        if not self.runtime.settings.erase_blocked or not self.capabilities & SURROUNDING_TEXT:
            return
        count = self.runtime.matcher.offending_length(text) - swallowed
        if count <= 0:
            return
        end = len(text) - swallowed
        self.erase_pending = (text[end - count:end], 0)
        self._erase_if_confirmed()

    def _erase_if_confirmed(self):
        """Delete the expected word if the field ends with it; otherwise look again."""
        self.erase_timer = 0
        if self.erase_pending is None:
            return GLib.SOURCE_REMOVE
        expected, attempt = self.erase_pending
        # Reading also asks the application for a fresh report.
        surrounding, cursor, anchor = self.get_surrounding_text()
        content = surrounding.get_text() if surrounding is not None else ""
        if (cursor == anchor and len(expected) <= cursor <= len(content)
                and content[cursor - len(expected):cursor] == expected):
            self.erase_pending = None
            self.delete_surrounding_text(-len(expected), len(expected))
        elif attempt < len(ERASE_RECHECK_MS):
            self.erase_pending = (expected, attempt + 1)
            self.erase_timer = GLib.timeout_add(ERASE_RECHECK_MS[attempt], self._erase_if_confirmed)
        else:
            self.erase_pending = None
        return GLib.SOURCE_REMOVE

    def _feedback(self):
        remaining = self.runtime.cooldown.remaining()
        count = math.ceil(remaining)
        message = f"Watch your language. Try again in {count} {'second' if count == 1 else 'seconds'}."
        self.update_auxiliary_text(IBus.Text.new_from_string(message), remaining > 0)
        if remaining <= 0:
            self.tick_id = 0
            return GLib.SOURCE_REMOVE
        return GLib.SOURCE_CONTINUE

    def finish(self, swallowed=0, erase=True):
        text = self.composition.text
        result = self.composition.finish()
        if result.blocked:
            if erase:
                self._erase(text, swallowed)
            self.runtime.intervene(result.seconds)
            self._feedback()
            if not self.tick_id:
                self.tick_id = GLib.timeout_add_seconds(1, self._feedback)
        # Safe text has already reached the application through its original
        # key events. Re-committing it would replace autocomplete/selection.
        return result.blocked

    def do_process_key_event(self, keyval, keycode, state):
        try:
            return self._process_key(keyval, state)
        except Exception:
            # A defect must never swallow keys or leave a stale word behind.
            # Report it without the typed text, forget the word, pass the key.
            sys.excepthook(*sys.exc_info())
            self.composition.clear()
            self.erase_pending = None
            return False

    def _process_key(self, keyval, state):
        if state & RELEASE_MASK:
            return False
        emergency = int(IBus.ModifierType.CONTROL_MASK | IBus.ModifierType.SHIFT_MASK)
        if keyval == IBus.KEY_F12 and state & emergency == emergency:
            self.runtime.pause()
            return True
        if self.private:
            return False
        if not self.runtime.active():
            self.reset_compose()
            self.composition.clear()
            return False
        if keyval in MODIFIER_KEYS:
            return False
        shortcut = bool(state & SHORTCUT_MASK)
        if self.runtime.cooldown.remaining() > 0:
            self._feedback()
            # Permit window management, navigation, editing and clipboard shortcuts.
            # Text and submit keys remain blocked in this input method.
            if shortcut and keyval not in (IBus.KEY_Return, IBus.KEY_KP_Enter):
                return False
            char = IBus.keyval_to_unicode(keyval)
            return bool(char or keyval in (IBus.KEY_Return, IBus.KEY_KP_Enter, IBus.KEY_Tab))
        if shortcut:
            self.reset_compose()
            if keyval in (IBus.KEY_Return, IBus.KEY_KP_Enter):
                return self.finish() if self.composition.text else False
            self.composition.clear()
            return False
        char = None
        composed = False
        if is_compose_start(keyval) or (self.composer and self.composer.composing):
            if self.composer and keyval in (IBus.KEY_Escape, IBus.KEY_BackSpace):
                self.reset_compose()
                return True
            try:
                if self.composer is None:
                    self.composer = Composer()
                status, composed_text = self.composer.feed(keyval)
            except RuntimeError:
                self.update_auxiliary_text(IBus.Text.new_from_string(
                    "Для Compose нужна системная библиотека libxkbcommon."), True)
                return True
            if status == "composing":
                return True
            if status == "composed":
                char = composed_text
                composed = True
                self.reset_compose()
            elif status == "cancelled":
                self.reset_compose()
            elif is_compose_start(keyval):
                return True
        if keyval == IBus.KEY_Escape:
            self.composition.clear()
            return False
        if keyval == IBus.KEY_BackSpace and self.composition.text:
            self.composition.backspace()
            # This Backspace still reaches the application, so its text is
            # about to change: leave it alone instead of erasing a stale tail.
            self.after_edit(erase=False)
            return False
        if keyval in (IBus.KEY_Delete, IBus.KEY_Left, IBus.KEY_Right, IBus.KEY_Home, IBus.KEY_End):
            self.composition.clear()
            return False
        if char is None:
            char = IBus.keyval_to_unicode(keyval)
        if composed and char and char.isspace():
            if not self.finish():
                self.commit_text(IBus.Text.new_from_string(char))
            return True
        if char and all(not c.isspace() and unicodedata.category(c) not in {"Cc", "Cs", "Cn"}
                        for c in char):
            if not self.composition.insert(char):
                # Validate a full buffer before any part can reach the client.
                if self.finish():
                    return True
                self.composition.insert(char)
            if self.after_edit(swallowed=len(char)):
                return True
            if composed:
                self.commit_text(IBus.Text.new_from_string(char))
                return True
            return False
        # Validate the tracked word without generating IME commits or preedit.
        return self.finish() if self.composition.text else False

    def do_set_content_type(self, purpose, hints):
        self.private = (purpose not in (IBus.InputPurpose.FREE_FORM, IBus.InputPurpose.ALPHA)
                        or bool(hints & IBus.InputHints.PRIVATE))
        self.forget()
        self._watch_surrounding()

    def do_set_capabilities(self, caps):
        self.capabilities = caps
        self._watch_surrounding()

    def do_focus_in(self):
        self.forget()
        purpose, hints = self.get_content_type()
        self.private = (purpose not in (IBus.InputPurpose.FREE_FORM, IBus.InputPurpose.ALPHA)
                        or bool(hints & IBus.InputHints.PRIVATE))
        self._watch_surrounding()
        if self.runtime.cooldown.remaining() > 0 and not self.private:
            self._feedback()

    def do_focus_out(self):
        # Never commit, delete or penalize text while focus is moving. The
        # native application owns its contents, selection and autocomplete.
        self.forget()
        self.private = False

    def do_reset(self):
        # A reset follows this engine's own deletion request in some clients;
        # it must not cancel the wait for that same request's confirmation.
        self.composition.clear()
        self.reset_compose()

    def do_disable(self):
        self.forget()

    def do_destroy(self):
        if self.tick_id:
            GLib.source_remove(self.tick_id)
            self.tick_id = 0
        self._cancel_erase()
        self.runtime.engines.discard(self)
        self.composition.clear()
        if self.composer is not None:
            self.composer.close()
            self.composer = None
        IBus.Engine.do_destroy(self)


class Factory(IBus.Factory):
    def __init__(self, bus, runtime):
        super().__init__(object_path=IBus.PATH_FACTORY, connection=bus.get_connection())
        self.runtime = runtime
        self.serial = 0

    def do_create_engine(self, name):
        if name not in ENGINES:
            raise ValueError("Unknown input method")
        self.serial += 1
        return MuteEngine(self.runtime, engine_name=name,
                          object_path=f"/org/freedesktop/IBus/MuteProfanity/Engine/{self.serial}",
                          connection=self.get_connection())


def main():
    IBus.init()
    bus = IBus.Bus.new()
    if not bus.is_connected():
        print("IBus недоступен. Запустите приложение в сеансе GNOME; run.py doctor — диагностика.",
              file=sys.stderr)
        return 1
    runtime = Runtime()
    factory = Factory(bus, runtime)
    loop = GLib.MainLoop()
    bus.connect("disconnected", lambda *_: loop.quit())
    if not bus.request_name(BUS_NAME, 0):
        print("Не удалось зарегистрировать метод ввода.", file=sys.stderr)
        return 1
    for sig in (signal.SIGINT, signal.SIGTERM):
        GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, sig, lambda: (loop.quit(), False)[1])
    loop.run()
    factory.destroy()
    return 0
