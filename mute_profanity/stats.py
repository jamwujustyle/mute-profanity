"""Local block counters: dates and counts, never typed text.

One small file records how many times the filter reacted on each day. It
exists to show progress (blocks today, days since the last one, the longest
clean run). No word, application or time of day is stored. Turn it off with
the ``track_stats`` setting; ``reset`` deletes what was collected.
"""

from dataclasses import dataclass
import datetime
import json
from pathlib import Path
import tempfile

from . import config

FILE_NAME = "stats.json"
TEMPORARY_PREFIX = ".stats-"
KEEP_DAYS = 400
MAX_COUNT = 10 ** 9


def stats_path() -> Path:
    return config.config_dir() / FILE_NAME


@dataclass(frozen=True)
class Summary:
    total: int = 0
    today: int = 0
    week: int = 0
    clean_days: int = 0
    best_clean_days: int = 0
    last_block: str | None = None
    since: str | None = None


def _day(value: object) -> datetime.date | None:
    try:
        return datetime.date.fromisoformat(value) if isinstance(value, str) else None
    except ValueError:
        return None


def _count(value: object) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        return 0
    return max(0, min(MAX_COUNT, value))


def _read() -> dict:
    """Return validated counters; a missing or damaged file is an empty history."""
    try:
        path = stats_path()
        if path.stat().st_size > 256 * 1024:
            return {}
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError, TypeError):
        return {}
    if not isinstance(data, dict):
        return {}
    days = data.get("days")
    counted = {}
    if isinstance(days, dict):
        for key, value in days.items():
            if _day(key) and _count(value):
                counted[key] = _count(value)
    started = data.get("started") if _day(data.get("started")) else None
    return {"started": started, "total": min(MAX_COUNT, max(_count(data.get("total")), sum(counted.values()))),
            "best_clean_days": _count(data.get("best_clean_days")), "days": counted}


def _write(data: dict) -> None:
    path = stats_path()
    path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile("w", encoding="utf-8", dir=path.parent,
                                         prefix=TEMPORARY_PREFIX, delete=False) as stream:
            temporary = Path(stream.name)
            json.dump(data, stream, ensure_ascii=False, indent=2, sort_keys=True)
            stream.write("\n")
        temporary.replace(path)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def _last_block(days: dict, before: datetime.date | None = None) -> datetime.date | None:
    dates = [day for day in map(_day, days) if day and (before is None or day < before)]
    return max(dates, default=None)


def record(today: datetime.date | None = None) -> None:
    """Count one reaction for today. Callers ignore OSError: counting is optional."""
    today = today or datetime.date.today()
    data = _read()
    started = _day(data.get("started")) or today
    days = data.get("days", {})
    key = today.isoformat()
    if key not in days:
        # The clean run that this reaction ends, measured like ``clean_days``.
        previous = _last_block(days, before=today) or started
        data["best_clean_days"] = max(data.get("best_clean_days", 0), max(0, (today - previous).days))
    days[key] = min(MAX_COUNT, days.get(key, 0) + 1)
    oldest = (today - datetime.timedelta(days=KEEP_DAYS)).isoformat()
    data["days"] = {day: count for day, count in days.items() if day >= oldest}
    data["total"] = min(MAX_COUNT, data.get("total", 0) + 1)
    data["started"] = min(started, today).isoformat()
    _write(data)


def summary(today: datetime.date | None = None) -> Summary:
    today = today or datetime.date.today()
    data = _read()
    if not data:
        return Summary()
    days = data["days"]
    week_start = (today - datetime.timedelta(days=6)).isoformat()
    last = _last_block(days)
    started = _day(data.get("started"))
    reference = last or started
    clean = max(0, (today - reference).days) if reference else 0
    return Summary(total=data["total"], today=days.get(today.isoformat(), 0),
                   week=sum(count for day, count in days.items() if week_start <= day <= today.isoformat()),
                   clean_days=clean, best_clean_days=max(data["best_clean_days"], clean),
                   last_block=last.isoformat() if last else None,
                   since=started.isoformat() if started else None)


def start(today: datetime.date | None = None) -> None:
    """Remember when counting began, so a clean run can be measured from it."""
    if not _read():
        _write({"started": (today or datetime.date.today()).isoformat(), "total": 0,
                "best_clean_days": 0, "days": {}})


def reset(restart: bool = False) -> None:
    """Delete the counters; with ``restart``, begin counting again from today."""
    stats_path().unlink(missing_ok=True)
    if restart:
        start()
