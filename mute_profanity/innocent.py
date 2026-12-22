"""Ordinary words that a profanity rule would otherwise catch.

Each alphabet has whole words and stems. A stem protects every word that
begins with it. The detector uses both in two ways: a covered word is never
a match, and while typed letters are still the beginning of a covered word
the immediate reaction waits for the word to end.

Entries are lower-case, written the way the detector compares them: English
as typed, Russian with ``ё`` as ``е`` and ``й`` as ``и``, and transliterated
Russian as Latin letters. They are compared with the word as typed, so an
entry never excuses a shorter word it could be squeezed into.

``tools/audit.py`` lists dictionary words that still match; that is how these
entries were found and how new ones should be.
"""

EN_WORDS = frozenset({
    # The mushroom, in its usual spellings.
    "shitake", "shitakes", "shitaki", "shiitake", "shiitakes", "shiitaki",
    # Biblical acacia wood and the place named after it.
    "shittah", "shittim",
})
EN_STEMS = ("shiite", "shiism")

RU_WORDS = frozenset({
    # A cut-off "себя" is a typo, not a word.
    "себ", "себею", "ебеи", "ебаи",
    # Forms of "сухой" and "безухий": a prefix chain followed by "-хую".
    "сухую", "всухую", "насухую", "безухую",
    # German "Herr" in Russian letters.
    "херр",
    # Boughs: the plural of "сук". The adjective forms ("сучье", "сучьих") stay blocked.
    "сучья", "сучьев", "сучьям", "сучьями", "сучьях",
    # Dialect "с себя".
    "ссебя",
})
RU_STEMS = (
    "себя", "себе", "себор", "себаст", "несебя", "отсебят", "всеблаг",
    "веб", "сваеб", "подебош", "подебат", "педикеб",
    "херсон", "херес", "херувим", "ахернар",
    "педикюр", "педикул",
    "агавн", "саговник", "срачиц", "дрочен",
    # Fasting and breaking a fast: говение, заговенье, разговение.
    "говени", "говень", "заговен", "разговен",
)

LAT_WORDS = frozenset({"hue", "hues", "huevos", "sebi"})
LAT_STEMS = ("herson", "kherson", "heres", "heruvim", "veb", "sebor", "sebast", "huygen", "huitzilo")
