"""Shared checks for the two personal lists: allowed words and blocked words."""

from collections.abc import Iterable

from .detector import stem_of

MAX_WORDS = 1000
MAX_WORD_CHARACTERS = 128


class WordError(ValueError):
    """A personal word cannot be saved; ``code`` names the reason for the interface texts."""

    def __init__(self, code: str):
        super().__init__(code)
        self.code = code


def issue(word: str, *, blocked: bool) -> str | None:
    """The reason a word cannot be saved, or None when it can."""
    if len(word) > MAX_WORD_CHARACTERS:
        return "too_long"
    if any(character.isspace() for character in word):
        return "spaces"
    if "*" in word and not blocked:
        return "allow_star"
    if "*" in word and stem_of(word) is None:
        return "stem"
    if not any(character.isalnum() for character in word):
        return "no_letters"
    return None


def cleaned(entries: Iterable[str], *, blocked: bool) -> list[str]:
    """Trimmed, lower-case, unique words in their original order, or WordError."""
    words = list(dict.fromkeys(entry.strip().casefold() for entry in entries if entry.strip()))
    if len(words) > MAX_WORDS:
        raise WordError("too_many")
    for word in words:
        code = issue(word, blocked=blocked)
        if code:
            raise WordError(code)
    return words
