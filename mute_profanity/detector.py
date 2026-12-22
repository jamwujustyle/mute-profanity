"""Small, offline Russian/English profanity filter.

This is a deliberately authored lexicon and morphology matcher, not a language
model.  It cannot determine intent, distinguish a quotation from swearing, or
promise a measured recall percentage.  ``Detector`` is reusable: its instance
contains rules and configured words, never previously checked text.

Work is bounded to the final 1,024 input characters, 128 characters per token,
and six adjacent pieces for punctuation disguises.  If the input was clipped,
an incomplete first token is ignored.  The typing service should pass its
current word; the larger limit also makes short sentence previews useful.

Matching uses NFKC/casefold, removes invisible format/combining characters,
recognizes common visual substitutions and leetspeak, and checks a second
phonetic Russian transliteration.  Repeated letters are collapsed for roots
without doubled letters.  English words with innocent continuations use
controlled endings instead of unrestricted substring searches.  Russian mat
uses explicit prefixes and roots; ``innocent.py`` protects real words.

Three precision rules keep ordinary typing quiet:

* A number is never a word.  Digits stand in for letters only inside a token
  with at least three real letters and more letters than digits, so ``sh1t``
  matches while ``455``, ``a55`` and ``eb1`` do not.
* English rules need at least one Latin letter.  A purely Cyrillic word is
  not read as an English look-alike.
* ``Detector.typing`` answers for a word that is still being typed.  It
  reports a match only once no further letters could turn the word into an
  innocent one; everything else waits for the word boundary.

``allow_words`` are whole-word exceptions and ``extra_words`` are whole-word
additions (plain text, never regular expressions).  Add a false-positive word
to the allowlist instead of disabling an entire language.
"""

from __future__ import annotations

from dataclasses import dataclass
import re
import unicodedata
from collections.abc import Iterable

from . import innocent


MAX_SCAN_CHARS = 1024
MAX_TOKEN_CHARS = 128
MAX_JOIN_PIECES = 6
MIN_LEET_LETTERS = 3
MIN_STEM_CHARS = 3


@dataclass(frozen=True, slots=True)
class Match:
    """A decision, with no copy of the user's typed text."""

    language: str
    category: str
    rule_id: str


_EN_STRONG = Match("en", "profanity", "en-strong")
_EN_SLUR = Match("en", "slur", "en-slur")
_EN_SHORT = Match("en", "abbreviation", "en-abbreviation")
_RU_MAT = Match("ru", "profanity", "ru-mat")
_RU_VULGAR = Match("ru", "profanity", "ru-vulgar")
_RU_SLUR = Match("ru", "slur", "ru-slur")
_RU_SHORT = Match("ru", "abbreviation", "ru-abbreviation")
_TOKEN = re.compile(r"[^\W_]+", re.UNICODE)
_REPEATS = re.compile(r"(.)\1+")
_STRETCHES = re.compile(r"(.)\1{2,}")
_CYRILLIC = re.compile(r"[а-яё]")
_LATIN = re.compile(r"[a-z]")

# Visual similarity and phonetic transliteration are separate: Cyrillic р
# looks like p, but sounds like r.  Combining the two indiscriminately creates
# many false positives in ordinary Russian.  Digits live in their own tables:
# they are applied only to tokens that are clearly words (see ``_keys``).
_EN_LOOKALIKES = {
    "а": "a", "е": "e", "о": "o", "р": "p", "с": "c", "у": "y",
    "х": "x", "к": "k", "м": "m", "т": "t", "в": "b", "н": "h",
    "і": "i", "ї": "i", "ј": "j", "ѕ": "s", "ӏ": "l", "ԁ": "d",
    "α": "a", "ο": "o", "ρ": "p", "κ": "k", "τ": "t", "χ": "x",
    "ι": "i", "ϲ": "c",
}
_EN_DIGITS = {"0": "o", "1": "i", "3": "e", "4": "a", "5": "s", "6": "b", "7": "t", "8": "b", "9": "g"}
_RU_LOOKALIKES = {
    "a": "а", "c": "с", "e": "е", "h": "н", "k": "к", "m": "м",
    "o": "о", "p": "р", "t": "т", "x": "х", "y": "у", "b": "в",
    "i": "и", "j": "и", "s": "с", "ё": "е", "й": "и", "і": "и",
    "ї": "и", "α": "а", "ο": "о", "ρ": "р", "κ": "к", "τ": "т", "χ": "х",
}
_RU_DIGITS = {"0": "о", "1": "и", "3": "з", "4": "ч", "6": "б"}
_RU_SOUNDS = {
    "а": "a", "б": "b", "в": "v", "г": "g", "д": "d", "е": "e",
    "ё": "e", "ж": "zh", "з": "z", "и": "i", "й": "y", "к": "k",
    "л": "l", "м": "m", "н": "n", "о": "o", "п": "p", "р": "r",
    "с": "s", "т": "t", "у": "u", "ф": "f", "х": "h", "ц": "ts",
    "ч": "ch", "ш": "sh", "щ": "shch", "ъ": "", "ы": "y", "ь": "",
    "э": "e", "ю": "yu", "я": "ya",
}
_TABLES = {
    False: (str.maketrans(_EN_LOOKALIKES), str.maketrans(_RU_LOOKALIKES), str.maketrans(_RU_SOUNDS)),
    True: (str.maketrans(_EN_LOOKALIKES | _EN_DIGITS), str.maketrans(_RU_LOOKALIKES | _RU_DIGITS),
           str.maketrans(_RU_SOUNDS | _EN_DIGITS)),
}
_LEET_SYMBOLS = {"$": "s", "@": "a"}
# Letters no rule names as a specific ending.  A match that survives two of
# them accepts any continuation, so more typing cannot make the word innocent.
# The Cyrillic ones also stay single neutral letters when transliterated.
_LATIN_PROBES, _CYRILLIC_PROBES = "qxj", "фгб"


def _prepare(text: str) -> str:
    # Slice before normalization: even hostile input cannot make this call
    # normalize an unbounded document.  Character expansion is bounded by Unicode.
    offset = max(0, len(text) - MAX_SCAN_CHARS)
    source = text[offset:]
    if offset and text[offset - 1].isalnum() and source[:1].isalnum():
        first_boundary = next((i for i, c in enumerate(source) if not c.isalnum()), len(source))
        source = source[first_boundary:]
    source = unicodedata.normalize("NFKC", source).casefold()
    source = "".join(c for c in source if unicodedata.category(c) not in {"Cf", "Mn", "Me"})
    result: list[str] = []
    index, length = 0, len(source)
    while index < length:
        char = source[index]
        if char in "$@":
            # ``$`` and ``@`` mask letters at either edge of a word (``$hit``,
            # ``a$$``, ``@$$hole``): a run of them next to a letter is letters.
            end = index
            while end < length and source[end] in "$@":
                end += 1
            masked = (bool(result) and result[-1].isalnum()) or (end < length and source[end].isalnum())
            result.extend(_LEET_SYMBOLS[symbol] if masked else symbol for symbol in source[index:end])
            index = end
            continue
        if (char in "!|" and result and result[-1].isalnum()
                and index + 1 < length and source[index + 1].isalnum()):
            # Punctuation everywhere except inside a word (``sh!t``).
            char = "i"
        result.append(char)
        index += 1
    return "".join(result)


def _squash(word: str) -> str:
    return _REPEATS.sub(r"\1", word)


def _unstretch(word: str) -> str:
    """Undo emphasis ("suuuka") but keep an ordinary doubled letter ("ebbing")."""
    return _STRETCHES.sub(r"\1", word)


def _leet(word: str) -> bool:
    """Whether digits in this token may be read as disguised letters."""
    digits = sum(char.isdigit() for char in word)
    if not digits:
        return True
    letters = sum(char.isalpha() for char in word)
    return letters >= MIN_LEET_LETTERS and letters > digits


def _keys(word: str, leet: bool) -> tuple[str, str, str]:
    english, russian, sounds = _TABLES[leet]
    return word.translate(english), word.translate(russian), word.translate(sounds)


class _Family:
    """Innocent words of one alphabet.

    Entries are compared with the word as typed, never with a form that has
    repeated letters collapsed: "херр" must not excuse the root it shortens to.
    """

    def __init__(self, words: Iterable[str], stems: Iterable[str]) -> None:
        self.words = frozenset(words)
        self.stems = tuple(sorted(stems))
        self.partial = frozenset(entry[:length] for entry in (*self.words, *self.stems)
                                 for length in range(1, len(entry)))

    def covers(self, key: str) -> bool:
        return key in self.words or key.startswith(self.stems)

    def may_complete(self, key: str) -> bool:
        return key in self.partial


_EN_INNOCENT = _Family(innocent.EN_WORDS, innocent.EN_STEMS)
_RU_INNOCENT = _Family(innocent.RU_WORDS, innocent.RU_STEMS)
_LAT_INNOCENT = _Family(innocent.LAT_WORDS, innocent.LAT_STEMS)


# The strong roots can take ordinary English compound endings.  Roots that
# also begin innocent words (ass, cock, dick, cum) have separate exact endings.
_EN_ROOTS = re.compile(
    r"(?:(?:mother|mutha|cluster|mind|brain|skull|butt|dumb|horse|holy|mega|super|un|re|out)?"
    r"(?:fuck[a-z]*|fuk(?:s|er[a-z]*|ing|in|ed|wit|off|up|head|face|you|ya)?|"
    r"fuq(?:s|er|ing|ed|you)?|fck[a-z]*)|"
    r"(?:bull|horse|dog|dip|jack|bat|ape|chicken|holy|dumb|no)?(?:shit[a-z]*|sht(?:s|ty|ting|ted|head|hole)?)|"
    r"(?:sonof|sonofa)?bitch[a-z]*|cunt[a-z]*|"
    r"bastard[a-z]*|bollocks[a-z]*|wank(?:er|ers|ing|ed)?|twat[a-z]*|"
    r"arse(?:s|hole[a-z]*)?|bugger[a-z]*|douche(?:s|bag[a-z]*)?|"
    r"whore(?:s|ish|dom|house|houses|monger|mongers)?|slut(?:s|ty|tish|shaming)?|"
    r"prick(?:s|head|heads)?)\Z"
)
_EN_CONTROLLED = re.compile(
    r"(?:a+s{2,}(?:e+s|hole[a-z]*|hat[a-z]*|wipe[a-z]*|face[a-z]*)?|"
    r"(?:bad|dumb|jack|smart|kiss|hard|fat|lame|wise)a+s{2,}(?:es)?|"
    r"dick(?:s|ed|ing|head[a-z]*|face[a-z]*|wad[a-z]*|bag[a-z]*|less|ish|suck[a-z]*)?|"
    r"cock(?:s|head[a-z]*|face[a-z]*|suck[a-z]*|block[a-z]*|womble[a-z]*)?|"
    r"cum(?:s|ming|shot|shots|dumpster|dumpsters)?|"
    r"pussy(?:ass)?|pussies)\Z"
)
_EN_SLURS = re.compile(r"(?:nigg(?:er[a-z]*|a(?:s|z)?)|fag(?:s|got[a-z]*|ot[a-z]*)?|retard(?:s|ed)?)\Z")
_EN_ABBREVIATIONS = re.compile(r"(?:wtf|stfu|gtfo|omfg|lmfao|ffs|fml|jfc|mofos?|mfers?)\Z")

_RU_PREFIX = (r"(?:(?:недо|пере|под[ъь]|раз[ъь]|без[ъь]|из[ъь]|об[ъь]|с[ъь]|в[ъь]|долбо|долба|раз|рас|без|бес|"
              r"при|про|под|воз|вз|вы|от|до|за|на|по|об|не|ни|ах|ох|о|а|у|в|с){0,3})")
_RU_MAT_ROOTS = re.compile(
    _RU_PREFIX + r"(?:ху[ияею][а-я]*|хул[иея]|п[ие]з[дж][а-я]*|еб[а-я]*)\Z"
)
_RU_BLYA = re.compile(r"(?:бля|(?:вы|за|на|по|при|раз|рас|о|у)?бля[дт][а-я]*|иоб[а-я]*)\Z")
# "хер" begins many foreign names (Херман, Херцог, Хёрли), so its endings are
# spelled out instead of accepting any continuation.
_RU_VULGAR_ROOTS = re.compile(
    _RU_PREFIX + r"(?:хер(?:а|у|ом|е|ы|ь[а-я]*|ам|ами|ах|ов[а-я]*|н[а-я]*|и[а-я]*|ач[а-я]*|ак[а-я]*|е[тлв][а-я]*)?|"
    r"говн[а-я]*|говен[а-я]*|дерьм[а-я]*|дермо(?:в[а-я]*|ед[а-я]*)?|жоп[а-я]*|"
    r"сра(?:ть|л[а-я]*|н[а-я]*|к[а-я]*|ч[а-я]*)|дроч[а-я]*|"
    r"залуп[а-я]*|г[ао]ндон[а-я]*|муда[кч][а-я]*|мудил[а-я]*)\Z"
)
# Checked before repeated letters are collapsed: the doubled letter is the root.
_RU_DOUBLED = re.compile(
    r"(?:об[оъь]?|за|на|по|вы|у|пере|недо|рас)?сс(?:ать|ал[а-я]*|ан[а-я]*|ыт|ышь|ым|ыте|ык[а-я]*|у|ут)\Z"
)
_RU_INSULTS = re.compile(
    r"(?:сук[аиуе](?:м[аи]?|х|и|й|ю|ми)?|суко[ию]|сучк[аиуе](?:м[аи]?|х|и|й|ю|ми)?|"
    r"сучко[ию]|суч(?:ар|он|ь)[а-я]*|сучен(?:ок|к[а-я]*|ыш[а-я]*)|сучии|"
    r"шлюх[а-я]*|шалав[а-я]*|ублюд[а-я]*|гавн[а-я]*)\Z"
)
_RU_SLURS = re.compile(r"(?:п[ие]д[ао]р[а-я]*|пидер[а-я]*|пидр[а-я]*|педик[а-я]*|педераст[а-я]*)\Z")
_RU_ABBREVIATIONS = re.compile(r"(?:нах|пох|пздц|хз|епта?)\Z")

# Transliterated Russian shares its letters with English, Spanish, pinyin and
# romaji, so these rules are narrower than the Cyrillic ones: the commonest
# root takes no one-letter consonant prefix and only its known endings.
_LAT_PREFIX = r"(?:(?:nedo|pere|pod|raz|ras|bez|bes|pri|pro|dolbo|dolba|vy|ot|do|za|na|po|ob|ne|ni|ah|oh|vo|o|a|u|v|s){0,3})"
_LAT_NARROW = r"(?:(?:nedo|pere|pod|raz|ras|bez|bes|pri|pro|vy|ot|do|za|na|po|ob|ne|ni|ah|oh|o|a){0,2})"
_LAT_MAT = re.compile(
    r"(?:" + _LAT_NARROW + r"[hx]u(?:[yij](?:a|u|ya|yu|ami|e[tl][a-z]*|ne[a-z]*|nya[a-z]*|nyu|ni|lo[a-z]*|"
    r"[oe]v[a-z]*|ar[a-z]*|ach[a-z]*|ak[a-z]*|sos[a-z]*)?|"
    r"e(?:m|v[a-z]*|t[a-z]*|l[a-z]*|sos[a-z]*|nn[a-z]*)|ya[a-z]*|yu[a-z]*)|"
    + _LAT_PREFIX + r"(?:p[ie]z(?:d|j|zh)[a-z]*|"
    r"(?:yeb|yob|eb|jeb|job)(?:at|al|an|nu|ni|uch|ut|et|em|is|os|la|lo|ly)[a-z]*|"
    r"(?:yeb|yob|eb|jeb|job)i|(?:dolbo|dolba)(?:eb|yeb|yob)[a-z]*))\Z"
)
_LAT_BLYA = re.compile(r"(?:bl(?:ya|ja|ia)(?:d[a-z]*|t[a-z]*)?)\Z")
_LAT_VULGAR = re.compile(
    _LAT_PREFIX + r"(?:[hx]er(?:nya[a-z]*|ni|nyu|nyami|ov[a-z]*)|"
    r"g[ao]vn[a-z]*|dermo(?:v[a-z]*|ed[a-z]*)?|zhop[a-z]*|zalup[a-z]*|"
    r"g[ao]ndon[a-z]*|mudak[a-z]*|mudil[a-z]*)\Z"
)
# No prefix chain here: with one, an ordinary name such as Asuka would match.
_LAT_INSULTS = re.compile(r"(?:suka|suki|cyk[auie]|suchka|shlyu[hx][a-z]*)\Z")
_LAT_SLURS = re.compile(r"(?:p[ie]d[ao]r[a-z]*|pider[a-z]*|pidr[a-z]*|pederast[a-z]*)\Z")
_LAT_HER = re.compile(r"(?:(?:na|ni|po|do|za|o|a)her(?:a|u|om)?|[xk]her|xer)\Z")

# Short, unmistakably masked spellings.  Separators alone are joined separately.
_MASK_EN = re.compile(
    r"(?:f[*#•]{1,2}k|f[*#•]ck|fu[*#•]k|s[h*#•][i*#•]t|"
    r"b[i*#•]tch|c[u*#•]nt|a[*#•]{2}hole)\Z"
)
_MASK_RU = re.compile(r"(?:бл[я*#•][дт*#•]?ь?|б[*#•]{3}ь|п[и*#•][з*#•][д*#•][а*#•]|х[у*#•][ияй*#•])\Z")
_JOIN_SEPARATORS = frozenset(" ._-*·•/\\~\t")


def stem_of(word: str) -> str | None:
    """The beginning named by a blocked word written as ``darn*``, else None.

    Such an entry blocks every word that starts with those letters.  Fewer
    than three letters would catch too much, so that is not a stem.
    """
    word = word.strip()
    if not word.endswith("*"):
        return None
    stem = word[:-1]
    return stem if len(stem) >= MIN_STEM_CHARS and "*" not in stem else None


class Detector:
    """Offline filter with editable additions (whole words or ``stem*``) and exceptions."""

    def __init__(
        self,
        *,
        filter_en: bool = True,
        filter_ru: bool = True,
        filter_abbreviations: bool = False,
        allow_words: Iterable[str] = (),
        extra_words: Iterable[str] = (),
    ) -> None:
        self.filter_en = bool(filter_en)
        self.filter_ru = bool(filter_ru)
        self.filter_abbreviations = bool(filter_abbreviations)
        self._allow: set[str] = set()
        self._extra: dict[str, Match] = {}
        self._stems: dict[str, Match] = {}
        for word in allow_words:
            prepared = _prepare(word)
            if prepared and len(prepared) <= MAX_TOKEN_CHARS:
                self._allow.update(self._configured_keys(prepared))
        for word in extra_words:
            stem = stem_of(word)
            prepared = _prepare(word if stem is None else stem)
            if prepared and len(prepared) <= MAX_TOKEN_CHARS:
                language = "ru" if _CYRILLIC.search(prepared) else "en"
                match = Match(language, "custom", "custom")
                for key in self._configured_keys(prepared):
                    (self._extra if stem is None else self._stems)[key] = match
        self._stem_lengths = sorted({len(key) for key in self._stems})

    @staticmethod
    def _configured_keys(word: str) -> set[str]:
        # A configured word is always reachable exactly as written.  Its digits
        # are also read as letters only when typed text would be read that way.
        keys = set(_keys(word, False))
        if _leet(word):
            keys.update(_keys(word, True))
        return keys

    def _stem(self, key: str) -> Match | None:
        for length in self._stem_lengths:
            if length > len(key):
                break
            match = self._stems.get(key[:length])
            if match:
                return match
        return None

    def _word(self, word: str) -> Match | None:
        if not word or len(word) > MAX_TOKEN_CHARS:
            return None
        leet = _leet(word)
        en, ru, phonetic = _keys(word, leet)
        if self._allow.intersection((en, ru, phonetic)):
            return None
        for key in (en, ru, phonetic):
            custom = self._extra.get(key) or self._stem(key)
            if custom and ((custom.language == "en" and self.filter_en) or (custom.language == "ru" and self.filter_ru)):
                return custom
        if not leet:
            # A number, a model name or an identifier: not a disguised word.
            return None
        cyrillic = bool(_CYRILLIC.search(word))
        latin = bool(_LATIN.search(word))
        en_short = _squash(en)
        # A purely Cyrillic word is Russian.  Reading it as English look-alike
        # letters turns "соскучился" into an English vulgarity.
        if self.filter_en and latin and not _EN_INNOCENT.covers(en):
            if _EN_ROOTS.fullmatch(en) or _EN_ROOTS.fullmatch(en_short) or _EN_CONTROLLED.fullmatch(en):
                return _EN_STRONG
            if _EN_SLURS.fullmatch(en) or _EN_SLURS.fullmatch(en_short):
                return _EN_SLUR
            if self.filter_abbreviations and _EN_ABBREVIATIONS.fullmatch(en):
                return _EN_SHORT
        if not self.filter_ru:
            return None
        if cyrillic:
            # Pure Latin text takes the phonetic path below.  Applying the
            # visual Cyrillic alphabet to every English word turns "spake"
            # into a Russian vulgarity.
            ru_short = _squash(ru)
            if _RU_INNOCENT.covers(ru):
                return None
            if _RU_MAT_ROOTS.fullmatch(ru_short) or _RU_BLYA.fullmatch(ru_short):
                return _RU_MAT
            if (_RU_VULGAR_ROOTS.fullmatch(ru_short) or _RU_INSULTS.fullmatch(ru_short)
                    or _RU_DOUBLED.fullmatch(ru)):
                return _RU_VULGAR
            if _RU_SLURS.fullmatch(ru_short):
                return _RU_SLUR
            if self.filter_abbreviations and _RU_ABBREVIATIONS.fullmatch(ru):
                return _RU_SHORT
        if latin:
            # Transliteration is for Latin typing.  Spelling a purely Cyrillic
            # word out in Latin letters ("ш" as "sh") invents roots it does not
            # contain: "высшую" would read as a prefix chain plus a vulgarity.
            sounds = _unstretch(phonetic)
            if _LAT_INNOCENT.covers(phonetic):
                return None
            if _LAT_MAT.fullmatch(sounds) or _LAT_BLYA.fullmatch(sounds):
                return _RU_MAT
            if (_LAT_VULGAR.fullmatch(sounds) or _LAT_INSULTS.fullmatch(sounds)
                    or _LAT_HER.fullmatch(sounds) or (sounds == "her" and cyrillic)):
                return _RU_VULGAR
            if _LAT_SLURS.fullmatch(sounds):
                return _RU_SLUR
        return None

    def _may_complete(self, word: str) -> bool:
        """Whether a typed token is still the beginning of a known innocent word."""
        en, ru, phonetic = _keys(word, _leet(word))
        # The same alphabets as in ``_word``: a Cyrillic word is not compared
        # with English or transliterated entries.
        if _CYRILLIC.search(word) and _RU_INNOCENT.may_complete(ru):
            return True
        return bool(_LATIN.search(word)) and (_EN_INNOCENT.may_complete(en)
                                              or _LAT_INNOCENT.may_complete(phonetic))

    def detect(self, text: str) -> Match | None:
        """Return the first detected category, or None; retain no input text."""
        if not isinstance(text, str):
            raise TypeError("text must be a string")
        if not text or not (self.filter_en or self.filter_ru):
            return None
        return self._detect(_prepare(text))

    def _detect(self, prepared: str) -> Match | None:
        # Check each printable token first, so a sentence never needs an
        # unbounded number of overlapping punctuation combinations.
        pieces = list(_TOKEN.finditer(prepared))
        for piece in pieces:
            result = self._word(piece.group())
            if result:
                return result
        for start, first in enumerate(pieces):
            joined = first.group()
            previous = first
            all_single = len(joined) == 1
            for following in pieces[start + 1 : start + MAX_JOIN_PIECES]:
                separator = prepared[previous.end() : following.start()]
                chunk = following.group()
                all_single = all_single and len(chunk) == 1
                if (
                    not separator or len(separator) > 3 or not set(separator) <= _JOIN_SEPARATORS
                    or (any(c.isspace() for c in separator) and not all_single)
                    or len(joined) + len(chunk) > MAX_TOKEN_CHARS
                ):
                    break
                joined += chunk
                result = self._word(joined)
                if result:
                    return result
                previous = following
        # Preserve asterisks for deliberately masked spellings.  Bounded,
        # whitespace-separated chunks also tolerate surrounding punctuation.
        for chunk in prepared.split():
            chunk = chunk.strip(".,!?;:()[]{}<>\"'`~_-\\/")
            if chunk in self._allow or len(chunk) > MAX_TOKEN_CHARS:
                continue
            if self.filter_en and _MASK_EN.fullmatch(chunk):
                return _EN_STRONG
            if self.filter_ru and _MASK_RU.fullmatch(chunk):
                return _RU_MAT
        return None

    def typing(self, text: str) -> Match | None:
        """Judge a word that has no boundary yet, for an immediate reaction.

        A match is reported only when it is settled: the rule accepts any
        continuation, and the letters so far do not begin a known innocent
        word.  ``ass`` therefore waits (``assume``), ``себ`` waits (``себя``)
        and ``asshole`` is reported at once.  An unsettled match is still
        returned by :meth:`detect` when the word ends.
        """
        match = self.detect(text)
        if match is None:
            return None
        prepared = _prepare(text)
        if not prepared or not prepared[-1].isalnum():
            # Punctuation already closed the word; nothing can extend it.
            return match
        # Only a word that matches on its own can still become an innocent
        # word. A match spelled across separators ("f.u.c.k") has no such reading.
        tokens = _TOKEN.findall(prepared)
        if tokens and self._word(tokens[-1]) and self._may_complete(tokens[-1]):
            return None
        alphabet = _CYRILLIC_PROBES if _CYRILLIC.match(prepared[-1]) else _LATIN_PROBES
        probes = [letter for letter in alphabet if letter != prepared[-1]][:2]
        return match if all(self._detect(prepared + letter) for letter in probes) else None


_DEFAULT = Detector()


def detect(text: str) -> Match | None:
    """Check using the built-in English and Russian rules."""
    return _DEFAULT.detect(text)
