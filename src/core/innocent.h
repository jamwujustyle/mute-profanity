/* Ordinary words that a profanity rule would otherwise catch.

   Each alphabet has whole words and stems. A stem protects every word that
   begins with it. The detector uses both in two ways: a covered word is never
   a match, and while typed letters are still the beginning of a covered word
   the immediate reaction waits for the word to end.

   Entries are lower-case, written the way the detector compares them: English
   as typed, Russian with "ё" as "е" and "й" as "и", and transliterated Russian
   as Latin letters. They are compared with the word as typed, so an entry
   never excuses a shorter word it could be squeezed into.

   tools/audit lists dictionary words that still match; that is how these
   entries were found and how new ones should be. */
#ifndef MUTE_INNOCENT_H
#define MUTE_INNOCENT_H

static const char *const MUTE_EN_WORDS[] = {
    /* The mushroom, in its usual spellings. */
    "shitake", "shitakes", "shitaki", "shiitake", "shiitakes", "shiitaki",
    /* Biblical acacia wood and the place named after it. */
    "shittah", "shittim",
};
static const char *const MUTE_EN_STEMS[] = {"shiite", "shiism"};

static const char *const MUTE_RU_WORDS[] = {
    /* A cut-off "себя" is a typo, not a word. */
    "себ", "себею", "ебеи", "ебаи",
    /* Forms of "сухой" and "безухий": a prefix chain followed by "-хую". */
    "сухую", "всухую", "насухую", "безухую",
    /* German "Herr" in Russian letters. */
    "херр",
    /* Boughs: the plural of "сук". The adjective forms ("сучье", "сучьих") stay blocked. */
    "сучья", "сучьев", "сучьям", "сучьями", "сучьях",
    /* Dialect "с себя". */
    "ссебя",
};
static const char *const MUTE_RU_STEMS[] = {
    "себя", "себе", "себор", "себаст", "несебя", "отсебят", "всеблаг",
    "веб", "сваеб", "подебош", "подебат", "педикеб",
    "херсон", "херес", "херувим", "ахернар",
    "педикюр", "педикул",
    "агавн", "саговник", "срачиц", "дрочен",
    /* Fasting and breaking a fast: говение, заговенье, разговение. */
    "говени", "говень", "заговен", "разговен",
};

static const char *const MUTE_LAT_WORDS[] = {"hue", "hues", "huevos", "sebi"};
static const char *const MUTE_LAT_STEMS[] = {
    "herson", "kherson", "heres", "heruvim", "veb", "sebor", "sebast", "huygen", "huitzilo",
};

#endif
