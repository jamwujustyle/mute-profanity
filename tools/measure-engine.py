#!/usr/bin/python3
"""Measure an input-method engine at rest inside the private IBus session.

Run through the private runner, which supplies the buses and folders:

    tools/test-ibus.sh /usr/bin/python3 tools/measure-engine.py build/mute-engine
    tools/test-ibus.sh /usr/bin/python3 tools/measure-engine.py /usr/bin/python3 run.py engine --ibus

The engine is started, used for a few ordinary words through a real input
context, then left alone for five seconds. Memory comes from the kernel's
accounting for that process; nothing is typed into any application.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import time

if os.environ.get("MUTE_IBUS_PRIVATE_DBUS") != "1" or "mute-ibus-test." not in os.environ.get("IBUS_ADDRESS", ""):
    raise SystemExit("Run this through tools/test-ibus.sh: it must not reach the desktop's own input bus.")

import gi

gi.require_version("IBus", "1.0")
from gi.repository import Gio, GLib, IBus  # noqa: E402

BUS_NAME = "org.freedesktop.IBus.MuteProfanity"
IDLE_SECONDS = 5.0


def status(pid: int) -> dict[str, int]:
    fields = {}
    for name in ("status", "smaps_rollup"):
        for line in Path(f"/proc/{pid}/{name}").read_text(encoding="ascii").splitlines():
            key, _, value = line.partition(":")
            if value.strip().endswith("kB") or key == "Threads":
                fields[key] = int(value.split()[0])
    return fields


def cpu_seconds(pid: int) -> float:
    fields = Path(f"/proc/{pid}/stat").read_text(encoding="ascii").rsplit(")", 1)[1].split()
    return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")


def main() -> int:
    command = sys.argv[1:]
    if not command:
        raise SystemExit(__doc__)
    IBus.init()
    bus = IBus.Bus.new()
    context = GLib.MainContext.default()

    def pump(seconds: float) -> None:
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            while context.pending():
                context.iteration(False)
            time.sleep(0.002)

    started = time.monotonic()
    engine = subprocess.Popen(command, stdin=subprocess.DEVNULL)
    try:
        while not bus.name_has_owner(BUS_NAME):
            if engine.poll() is not None or time.monotonic() - started > 10:
                raise SystemExit("The engine did not register with the private IBus.")
            time.sleep(0.005)
        startup = time.monotonic() - started
        registered = status(engine.pid)

        client = bus.create_input_context("mute-measure")
        client.set_capabilities(int(IBus.Capabilite.PREEDIT_TEXT | IBus.Capabilite.AUXILIARY_TEXT | IBus.Capabilite.FOCUS))
        client.focus_in()
        answers = []

        def answered(source, result, _data):
            try:
                source.call_finish(result)
                answers.append(True)
            except GLib.Error:
                # Newer daemons refuse a per-context engine while one engine
                # serves every context; the global engine is set instead.
                answers.append(False)

        client.call("SetEngine", GLib.Variant("(s)", ("mute-en",)), Gio.DBusCallFlags.NONE, 1500, None,
                    answered, None)
        while not answers:
            pump(0.01)
        if not answers[0]:
            bus.set_global_engine("mute-en")
        pump(0.3)
        handled = []
        sentence = "hello world, this is an ordinary sentence. "
        for character in sentence:
            client.process_key_event_async(IBus.unicode_to_keyval(character), 0, 0, 1500, None,
                                           lambda source, result, _data: handled.append(
                                               source.process_key_event_async_finish(result)), None)
            pump(0.01)
        pump(0.3)
        if len(handled) != len(sentence) or any(handled):
            raise SystemExit(f"The engine did not pass ordinary keys through: {handled}")

        before = cpu_seconds(engine.pid)
        pump(IDLE_SECONDS)
        idle_cpu = cpu_seconds(engine.pid) - before
        rest = status(engine.pid)
        print(json.dumps({
            "command": " ".join(command),
            "seconds_until_registered": round(startup, 3),
            "resident_mib_once_registered": round(registered["VmRSS"] / 1024, 2),
            "resident_mib_at_rest": round(rest["VmRSS"] / 1024, 2),
            "of_which_private_mib": round((rest["Private_Clean"] + rest["Private_Dirty"]) / 1024, 2),
            "proportional_mib_at_rest": round(rest["Pss"] / 1024, 2),
            "threads": rest["Threads"],
            "idle_cpu_percent": round(idle_cpu / IDLE_SECONDS * 100, 4),
            "keys_passed_through": len(handled),
        }, indent=2))
        client.focus_out()
        client.destroy()
        pump(0.05)
    finally:
        engine.terminate()
        try:
            engine.wait(timeout=5)
        except subprocess.TimeoutExpired:
            engine.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
