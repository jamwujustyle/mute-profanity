"""On-demand Windows preferences and cooldown screens, using only Tk/stdlib.

The background hook process is separate. Closing this UI never stops it. Input
suppression belongs to the Windows backend, not to a Tk keyboard grab.
"""

from __future__ import annotations

import argparse
from dataclasses import replace
import math
import os
from pathlib import Path
import subprocess
import sys
import time

from . import config, stats
from .i18n import Texts
from .words import WordError, cleaned


def save_settings(settings):
    config.save(settings)
    try:
        from .windows import refresh

        refresh()
    except (ImportError, OSError, RuntimeError):
        # No running backend is normal before the first background start.
        pass


def word_lines(text: str, *, blocked: bool = False) -> list[str]:
    """The words of one editor, or WordError (a ValueError) naming what is wrong."""
    return cleaned(text.splitlines(), blocked=blocked)


def monitor_rectangles() -> list[tuple[int, int, int, int]]:
    """Return physical monitor rectangles, including negative desktop origins."""
    if os.name != "nt":
        return []
    import ctypes
    from ctypes import wintypes

    user32 = ctypes.WinDLL("user32", use_last_error=True)
    result = []
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HANDLE, wintypes.HDC,
                                      ctypes.POINTER(wintypes.RECT), wintypes.LPARAM)

    def collect(_monitor, _dc, rectangle, _data):
        area = rectangle.contents
        result.append((area.left, area.top, area.right - area.left, area.bottom - area.top))
        return True

    callback = callback_type(collect)
    user32.EnumDisplayMonitors.argtypes = (wintypes.HDC, ctypes.POINTER(wintypes.RECT), callback_type, wintypes.LPARAM)
    user32.EnumDisplayMonitors.restype = wintypes.BOOL
    user32.EnumDisplayMonitors(None, None, callback, 0)
    if not result:
        result = [(user32.GetSystemMetrics(76), user32.GetSystemMetrics(77),
                   user32.GetSystemMetrics(78), user32.GetSystemMetrics(79))]
    return result


def place_overlay(window, rectangle):
    left, top, width, height = rectangle
    window.geometry(f"{width}x{height}+0+0")
    window.update_idletasks()
    if os.name == "nt":
        import ctypes
        from ctypes import wintypes

        user32 = ctypes.WinDLL("user32", use_last_error=True)
        user32.GetAncestor.argtypes = (wintypes.HWND, wintypes.UINT)
        user32.GetAncestor.restype = wintypes.HWND
        user32.SetWindowPos.argtypes = (wintypes.HWND, wintypes.HWND, ctypes.c_int, ctypes.c_int,
                                       ctypes.c_int, ctypes.c_int, wintypes.UINT)
        user32.SetWindowPos.restype = wintypes.BOOL
        handle = user32.GetAncestor(window.winfo_id(), 2) or window.winfo_id()
        if not user32.SetWindowPos(handle, -1, left, top, width, height, 0x0040):
            raise OSError(ctypes.get_last_error(), "Cannot position the cooldown screen")
    else:
        window.geometry(f"{width}x{height}{left:+d}{top:+d}")


class Preferences:
    FLAGS = ("enabled", "instant_trigger", "erase_blocked", "escalate", "beep",
             "filter_ru", "filter_en", "filter_abbreviations", "track_stats")

    def __init__(self, root):
        import tkinter as tk
        from tkinter import ttk

        self.tk, self.ttk, self.root = tk, ttk, root
        self.settings = config.load()
        self.text = text = Texts(self.settings.ui_language)
        self.closed = False
        self.process = None
        self.process_started = 0.0
        root.title("Тише / Mute")
        root.geometry("620x760")
        root.minsize(500, 460)
        root.protocol("WM_DELETE_WINDOW", root.destroy)
        root.bind("<Destroy>", self._destroyed, add=True)
        style = ttk.Style(root)
        if "vista" in style.theme_names():
            style.theme_use("vista")
        style.configure("Title.TLabel", font=("Segoe UI", 22, "bold"))
        style.configure("Section.TLabel", font=("Segoe UI", 10, "bold"))
        root.columnconfigure(0, weight=1)
        root.rowconfigure(0, weight=1)

        scroll = ttk.Frame(root)
        scroll.grid(row=0, column=0, sticky="nsew")
        scroll.columnconfigure(0, weight=1)
        scroll.rowconfigure(0, weight=1)
        canvas = tk.Canvas(scroll, highlightthickness=0)
        bar = ttk.Scrollbar(scroll, orient="vertical", command=canvas.yview)
        canvas.configure(yscrollcommand=bar.set)
        canvas.grid(row=0, column=0, sticky="nsew")
        bar.grid(row=0, column=1, sticky="ns")
        page = ttk.Frame(canvas, padding=24)
        page.columnconfigure(0, weight=1)
        page_id = canvas.create_window((0, 0), window=page, anchor="nw")
        canvas.bind("<Configure>", lambda event: canvas.itemconfigure(page_id, width=event.width))
        page.bind("<Configure>", lambda _event: canvas.configure(scrollregion=canvas.bbox("all")))
        root.bind("<MouseWheel>", lambda event: canvas.yview_scroll(int(-event.delta / 120), "units"))
        row = 0

        def place(widget, *, gap=10, sticky="ew"):
            nonlocal row
            widget.grid(row=row, column=0, sticky=sticky, pady=(0, gap))
            row += 1
            return widget

        def label(text_value, *, style_name="TLabel", gap=10, parent=None):
            widget = ttk.Label(parent or page, text=text_value, wraplength=500 if parent else 540, style=style_name)
            return place(widget, gap=gap) if parent is None else widget

        def group(title):
            frame = ttk.LabelFrame(page, text=title, padding=12)
            frame.columnconfigure(0, weight=1)
            return place(frame, gap=16)

        self.flags = {field: tk.BooleanVar(value=getattr(self.settings, field)) for field in self.FLAGS}

        def checks(frame, *fields):
            for field, title, hint in fields:
                ttk.Checkbutton(frame, text=title, variable=self.flags[field]).pack(anchor="w", pady=3)
                if hint:
                    label(hint, parent=frame).pack(anchor="w", padx=(22, 0), pady=(0, 6))

        def number(frame, title, value, low, high):
            line = ttk.Frame(frame)
            line.pack(fill="x", pady=(6, 0))
            ttk.Label(line, text=title).pack(side="left")
            variable = tk.StringVar(value=str(value))
            ttk.Spinbox(line, from_=low, to=high, increment=1, textvariable=variable, width=5).pack(side="right")
            return variable

        label(text("win_heading"), style_name="Title.TLabel")
        label(text("win_intro"))
        self.status = tk.StringVar()
        place(ttk.Label(page, textvariable=self.status, wraplength=540), gap=14)
        actions = place(ttk.Frame(page), gap=18)
        self.start_button = ttk.Button(actions, text=text("win_start"), command=self._start)
        self.start_button.pack(side="left", padx=(0, 8))
        self.stop_button = ttk.Button(actions, text=text("win_stop"), command=self._stop)
        self.stop_button.pack(side="left")

        behavior = group(text("win_behavior"))
        checks(behavior, ("enabled", text("enabled"), None),
               ("instant_trigger", text("instant"), text("instant_hint")),
               ("erase_blocked", text("erase"), text("erase_hint")),
               ("escalate", text("escalate"), None), ("beep", text("beep"), None))
        self.cooldown = number(behavior, text("cooldown"), self.settings.cooldown_seconds, 3, 60)

        checks(group(text("win_filter")), ("filter_ru", text("filter_ru"), None),
               ("filter_en", text("filter_en"), None),
               ("filter_abbreviations", f"{text('abbreviations')} ({text('abbreviations_hint').rstrip('.')})", None))

        self.editors = {}
        for field, title, hint in (
            ("allow_words", text("allow_title"), text("allow_hint")),
            ("extra_words", text("extra_title"), f"{text('extra_hint')} {text('win_extra_note')}"),
        ):
            label(title, style_name="Section.TLabel", gap=4)
            label(hint, gap=6)
            editor = tk.Text(page, height=3, wrap="none", relief="solid", borderwidth=1,
                             font=("Segoe UI", 10), undo=False)
            editor.insert("1.0", "\n".join(getattr(self.settings, field)))
            self.editors[field] = place(editor, gap=16)

        progress = group(text("stats_title"))
        checks(progress, ("track_stats", text("track_stats"), text("track_stats_hint")))
        self.stats_summary = tk.StringVar()
        ttk.Label(progress, textvariable=self.stats_summary, wraplength=500).pack(anchor="w", pady=(4, 8))
        self.reset_button = ttk.Button(progress, text=text("stats_reset"), command=self._reset_stats)
        self.reset_button.pack(anchor="w")

        other = group(text("win_other"))
        self.pause_minutes = number(other, text("pause_minutes"), self.settings.pause_minutes, 1, 120)
        label(text("pause_minutes_hint"), parent=other).pack(anchor="w", pady=(2, 0))
        language_line = ttk.Frame(other)
        language_line.pack(fill="x", pady=(12, 0))
        ttk.Label(language_line, text=text("ui_language")).pack(side="left")
        self.language_codes = {text(f"language_{choice}"): choice for choice in config.UI_LANGUAGES}
        self.language = tk.StringVar(value=text(f"language_{self.settings.ui_language}"))
        ttk.Combobox(language_line, textvariable=self.language, values=list(self.language_codes),
                     state="readonly", width=12).pack(side="right")
        label(text("ui_language_hint"), parent=other).pack(anchor="w", pady=(2, 0))

        tester = group(text("tester_title"))
        tester_line = ttk.Frame(tester)
        tester_line.pack(fill="x")
        self.test_entry = tk.StringVar()
        entry = ttk.Entry(tester_line, textvariable=self.test_entry)
        entry.pack(side="left", fill="x", expand=True, padx=(0, 8))
        entry.bind("<Return>", lambda _event: self._test_word())
        ttk.Button(tester_line, text=text("tester_button"), command=self._test_word).pack(side="right")
        self.test_result = tk.StringVar(value=f"{text('tester_note')} {text('win_extra_note')}")
        ttk.Label(tester, textvariable=self.test_result, wraplength=500).pack(anchor="w", pady=(8, 0))

        label(text("dictionaries_title"), style_name="Section.TLabel", gap=4)
        label(f"{text('dictionaries_text')} {text('win_dictionaries_note')}")
        place(ttk.Button(page, text=text("open_dictionaries"), command=self._open_dictionaries), gap=16, sticky="w")
        label(text("win_privacy"))

        footer = ttk.Frame(root, padding=(18, 12))
        footer.grid(row=1, column=0, sticky="ew")
        footer.columnconfigure(0, weight=1)
        self.message = tk.StringVar()
        ttk.Label(footer, textvariable=self.message, wraplength=560).grid(row=0, column=0, sticky="ew", pady=(0, 8))
        buttons = ttk.Frame(footer)
        buttons.grid(row=1, column=0, sticky="ew")
        self.pause_label = tk.StringVar()
        ttk.Button(buttons, textvariable=self.pause_label, command=self._pause).pack(side="left", padx=(0, 8))
        ttk.Button(buttons, text=text("resume_button"), command=self._resume).pack(side="left")
        ttk.Button(buttons, text=text("save_button"), command=self._save).pack(side="right")
        self.pause_minutes.trace_add("write", lambda *_: self._pause_length_changed())
        self._pause_length_changed()
        self._refresh_status()

    def _whole(self, variable, low, high, key):
        try:
            value = int(variable.get())
        except ValueError:
            raise ValueError(self.text(key)) from None
        if not low <= value <= high:
            raise ValueError(self.text(key))
        return value

    def _read_settings(self):
        seconds = self._whole(self.cooldown, 3, 60, "win_cooldown_invalid")
        minutes = self._whole(self.pause_minutes, 1, 120, "win_pause_invalid")
        values = {field: variable.get() for field, variable in self.flags.items()}
        try:
            for field, editor in self.editors.items():
                values[field] = word_lines(editor.get("1.0", "end-1c"), blocked=field == "extra_words")
        except WordError as error:
            raise ValueError(self.text.word_error(error)) from None
        choice = self.language.get()
        return replace(config.load(), cooldown_seconds=seconds, pause_minutes=minutes,
                       ui_language=self.language_codes.get(choice, choice), **values)

    def _save(self, *, paused_until=None):
        try:
            settings = self._read_settings()
            if paused_until is not None:
                settings = replace(settings, paused_until=paused_until)
            save_settings(settings)
            self.settings = settings
            self.message.set(self.text("saved"))
            return True
        except (OSError, ValueError) as error:
            self.message.set(self.text("save_failed", error=error))
            return False

    def _pause_length_changed(self):
        try:
            minutes = self._whole(self.pause_minutes, 1, 120, "win_pause_invalid")
        except ValueError:
            return
        self.pause_label.set(self.text("pause_button", minutes=minutes))

    def _pause(self):
        try:
            minutes = self._whole(self.pause_minutes, 1, 120, "win_pause_invalid")
        except ValueError as error:
            self.message.set(self.text("save_failed", error=error))
            return
        if self._save(paused_until=time.time() + minutes * 60):
            self.message.set(self.text("paused", minutes=minutes))

    def _resume(self):
        if self._save(paused_until=0):
            self.message.set(self.text("win_resumed"))

    def _reset_stats(self):
        try:
            stats.reset(restart=config.load().track_stats)
        except OSError as error:
            self.message.set(str(error))
            return
        self._refresh_stats()
        self.message.set(self.text("stats_reset_done"))

    def _refresh_stats(self):
        summary = stats.summary()
        if summary.since is None:
            self.stats_summary.set(self.text("stats_none"))
        else:
            self.stats_summary.set(
                self.text("stats_counts", today=summary.today, week=summary.week, total=summary.total) + "\n"
                + self.text("stats_clean", clean=summary.clean_days, best=summary.best_clean_days))
        self.reset_button.configure(state="normal" if summary.since is not None else "disabled")

    def _test_word(self):
        value = self.test_entry.get().strip()
        if not value:
            self.test_result.set(self.text("tester_empty"))
            return
        try:
            from .core import Matcher, judge
            from .wordlists import WordLists

            settings = self._read_settings()
            lists = WordLists(config.wordlist_dir())
            lists.reload()
            verdict = judge(Matcher(settings, lists), settings, value)
            if verdict.match is None:
                self.test_result.set(self.text("tester_allowed"))
            else:
                self.test_result.set(self.text(
                    "tester_blocked_now" if verdict.immediate else "tester_blocked_end",
                    rule=self.text.rule(verdict.match)))
        except (OSError, ValueError) as error:
            self.test_result.set(self.text("tester_failed", error=error))

    def _start(self):
        self.flags["enabled"].set(True)
        if self._save(paused_until=0):
            self._run_command("enable")

    def _stop(self):
        self.flags["enabled"].set(False)
        if self._save():
            self._run_command("disable")

    def _run_command(self, action):
        if self.process is not None:
            return
        from .launch import command

        try:
            self.process = subprocess.Popen(command(action), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                             text=True, encoding="utf-8", errors="replace",
                                             env={**os.environ, "PYTHONIOENCODING": "utf-8"},
                                             creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        except OSError as error:
            self.message.set(str(error))
            return
        self.process_started = time.monotonic()
        self.start_button.configure(state="disabled")
        self.stop_button.configure(state="disabled")
        self.message.set(self.text("win_updating"))
        self.root.after(100, self._poll_command)

    def _poll_command(self):
        if self.closed or self.process is None:
            return
        if self.process.poll() is None:
            if time.monotonic() - self.process_started < 20:
                self.root.after(100, self._poll_command)
                return
            self.process.kill()
            output, error = self.process.communicate()
            self.message.set(self.text("win_timeout"))
        else:
            output, error = self.process.communicate()
            self.message.set((output if self.process.returncode == 0
                              else error or output or self.text("win_update_failed")).strip())
        self.process = None
        self.start_button.configure(state="normal")
        self.stop_button.configure(state="normal")

    def _refresh_status(self):
        if self.closed:
            return
        try:
            from .windows import is_ready

            running = is_ready()
        except (ImportError, OSError, AttributeError):
            running = None
        settings = config.load()
        if running is False:
            status = self.text("win_not_running")
        elif running is None:
            status = self.text("win_unavailable")
        elif not settings.enabled:
            status = self.text("win_disabled")
        elif settings.paused_until > time.time():
            status = self.text("win_paused", time=time.strftime("%H:%M", time.localtime(settings.paused_until)))
        else:
            status = self.text("win_running")
        self.status.set(status)
        self._refresh_stats()
        self.root.after(3000, self._refresh_status)

    def _open_dictionaries(self):
        directory = config.wordlist_dir()
        try:
            directory.mkdir(parents=True, exist_ok=True)
            os.startfile(str(directory))
        except (OSError, AttributeError) as error:
            self.message.set(f"{self.text('dictionary_folder', path=directory)}. {error}")

    def _destroyed(self, event):
        if event.widget == self.root:
            self.closed = True


class Intervention:
    def __init__(self, root, seconds):
        import tkinter as tk
        from tkinter import ttk

        seconds = max(0, min(60, seconds))
        self.root = root
        self.closed = False
        self.deadline = time.monotonic() + max(0, seconds)
        self.duration = max(0.001, seconds)
        self.countdowns = []
        self.progress = []
        self.surfaces = [root]
        screens = monitor_rectangles() or [(0, 0, root.winfo_screenwidth(), root.winfo_screenheight())]
        for index, rectangle in enumerate(screens):
            window = root if index == 0 else tk.Toplevel(root)
            if index:
                self.surfaces.append(window)
            window.title("Watch your language.")
            window.overrideredirect(True)
            window.attributes("-topmost", True)
            window.configure(background="#18271f")
            window.protocol("WM_DELETE_WINDOW", lambda: None)
            window.bind("<KeyPress>", self._key_press)
            content = tk.Frame(window, background="#18271f", padx=32, pady=32)
            content.place(relx=0.5, rely=0.5, anchor="center")
            for text, font in (("Watch your language.", ("Segoe UI", 32, "bold")),
                               ("Profanity blocked. Take a breath and rephrase.", ("Segoe UI", 13))):
                tk.Label(content, text=text, font=font, foreground="#f2f6f2", background="#18271f",
                         wraplength=max(240, rectangle[2] - 80), justify="left").pack(anchor="w", pady=(0, 25))
            variable = tk.StringVar()
            self.countdowns.append(variable)
            tk.Label(content, textvariable=variable, font=("Segoe UI", 13), foreground="#f2f6f2",
                     background="#18271f").pack(anchor="w", pady=(0, 20))
            progress = ttk.Progressbar(content, maximum=1, length=min(500, rectangle[2] - 80))
            progress.pack(fill="x", pady=(0, 20))
            self.progress.append(progress)
            tk.Label(content, text="Emergency pause: Ctrl+Shift+F12", font=("Segoe UI", 10),
                     foreground="#b9c9be", background="#18271f").pack(anchor="w")
            place_overlay(window, rectangle)
        root.focus_force()
        if config.load().beep:
            try:
                import winsound

                winsound.MessageBeep(winsound.MB_ICONEXCLAMATION)
            except (ImportError, OSError, RuntimeError):
                root.bell()
        self._tick()

    def _tick(self):
        if self.closed:
            return
        remaining = max(0, self.deadline - time.monotonic())
        settings = config.load()
        if remaining <= 0 or not settings.enabled or settings.paused_until > time.time():
            self.closed = True
            self.root.destroy()
            return
        for countdown, progress in zip(self.countdowns, self.progress):
            count = math.ceil(remaining)
            countdown.set(f"Try again in {count} {'second' if count == 1 else 'seconds'}.")
            progress.configure(value=min(1, 1 - remaining / self.duration))
        self.root.after(100, self._tick)

    def _key_press(self, event):
        if event.keysym == "F12" and event.state & 0x0005 == 0x0005:
            try:
                settings = config.load()
                save_settings(replace(settings, paused_until=time.time() + settings.pause_minutes * 60))
            except OSError:
                pass
            self.closed = True
            self.root.destroy()
        return "break"


def main(argv=None):
    parser = argparse.ArgumentParser(description="Тише / Mute — offline input filter")
    parser.add_argument("--settings", action="store_true")
    parser.add_argument("--intervention", type=float, metavar="SECONDS")
    args = parser.parse_args(argv)
    if args.intervention is not None and not math.isfinite(args.intervention):
        parser.error("SECONDS must be finite")
    try:
        import tkinter as tk
    except ImportError as error:
        print(f"Mute: {error}", file=sys.stderr)
        return 1
    try:
        if os.name == "nt":
            import ctypes

            ctypes.WinDLL("user32").SetProcessDPIAware()
        root = tk.Tk()
        if args.intervention is None:
            application = Preferences(root)
        else:
            application = Intervention(root, args.intervention)
        root.mainloop()
        return 0
    except (tk.TclError, OSError, ValueError) as error:
        print(f"Mute: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
