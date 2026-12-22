#include "detector.h"

#include <stdlib.h>
#include <string.h>

#include "innocent.h"
#include "rx.h"

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

static const mute_match EN_STRONG = {"en", "profanity", "en-strong", false, false};
static const mute_match EN_SLUR = {"en", "slur", "en-slur", false, false};
static const mute_match EN_SHORT = {"en", "abbreviation", "en-abbreviation", false, false};
static const mute_match RU_MAT = {"ru", "profanity", "ru-mat", false, false};
static const mute_match RU_VULGAR = {"ru", "profanity", "ru-vulgar", false, false};
static const mute_match RU_SLUR = {"ru", "slur", "ru-slur", false, false};
static const mute_match RU_SHORT = {"ru", "abbreviation", "ru-abbreviation", false, false};
static const mute_match CUSTOM_EN = {"en", "custom", "custom", false, false};
static const mute_match CUSTOM_RU = {"ru", "custom", "custom", false, false};

/* ---- rules ---- */

/* The strong roots can take ordinary English compound endings. Roots that
   also begin innocent words (ass, cock, dick, cum) have separate exact endings. */
#define EN_ROOTS \
    "(?:(?:mother|mutha|cluster|mind|brain|skull|butt|dumb|horse|holy|mega|super|un|re|out)?" \
    "(?:fuck[a-z]*|fuk(?:s|er[a-z]*|ing|in|ed|wit|off|up|head|face|you|ya)?|" \
    "fuq(?:s|er|ing|ed|you)?|fck[a-z]*)|" \
    "(?:bull|horse|dog|dip|jack|bat|ape|chicken|holy|dumb|no)?(?:shit[a-z]*|sht(?:s|ty|ting|ted|head|hole)?)|" \
    "(?:sonof|sonofa)?bitch[a-z]*|cunt[a-z]*|" \
    "bastard[a-z]*|bollocks[a-z]*|wank(?:er|ers|ing|ed)?|twat[a-z]*|" \
    "arse(?:s|hole[a-z]*)?|bugger[a-z]*|douche(?:s|bag[a-z]*)?|" \
    "whore(?:s|ish|dom|house|houses|monger|mongers)?|slut(?:s|ty|tish|shaming)?|" \
    "prick(?:s|head|heads)?)\\Z"
#define EN_CONTROLLED \
    "(?:a+s{2,}(?:e+s|hole[a-z]*|hat[a-z]*|wipe[a-z]*|face[a-z]*)?|" \
    "(?:bad|dumb|jack|smart|kiss|hard|fat|lame|wise)a+s{2,}(?:es)?|" \
    "dick(?:s|ed|ing|head[a-z]*|face[a-z]*|wad[a-z]*|bag[a-z]*|less|ish|suck[a-z]*)?|" \
    "cock(?:s|head[a-z]*|face[a-z]*|suck[a-z]*|block[a-z]*|womble[a-z]*)?|" \
    "cum(?:s|ming|shot|shots|dumpster|dumpsters)?|" \
    "pussy(?:ass)?|pussies)\\Z"
#define EN_SLURS "(?:nigg(?:er[a-z]*|a(?:s|z)?)|fag(?:s|got[a-z]*|ot[a-z]*)?|retard(?:s|ed)?)\\Z"
#define EN_ABBREVIATIONS "(?:wtf|stfu|gtfo|omfg|lmfao|ffs|fml|jfc|mofos?|mfers?)\\Z"

#define RU_PREFIX \
    "(?:(?:недо|пере|под[ъь]|раз[ъь]|без[ъь]|из[ъь]|об[ъь]|с[ъь]|в[ъь]|долбо|долба|раз|рас|без|бес|" \
    "при|про|под|воз|вз|вы|от|до|за|на|по|об|не|ни|ах|ох|о|а|у|в|с){0,3})"
#define RU_MAT_ROOTS RU_PREFIX "(?:ху[ияею][а-я]*|хул[иея]|п[ие]з[дж][а-я]*|еб[а-я]*)\\Z"
#define RU_BLYA "(?:бля|(?:вы|за|на|по|при|раз|рас|о|у)?бля[дт][а-я]*|иоб[а-я]*)\\Z"
/* "хер" begins many foreign names (Херман, Херцог, Хёрли), so its endings are
   spelled out instead of accepting any continuation. */
#define RU_VULGAR_ROOTS \
    RU_PREFIX "(?:хер(?:а|у|ом|е|ы|ь[а-я]*|ам|ами|ах|ов[а-я]*|н[а-я]*|и[а-я]*|ач[а-я]*|ак[а-я]*|е[тлв][а-я]*)?|" \
    "говн[а-я]*|говен[а-я]*|дерьм[а-я]*|дермо(?:в[а-я]*|ед[а-я]*)?|жоп[а-я]*|" \
    "сра(?:ть|л[а-я]*|н[а-я]*|к[а-я]*|ч[а-я]*)|дроч[а-я]*|" \
    "залуп[а-я]*|г[ао]ндон[а-я]*|муда[кч][а-я]*|мудил[а-я]*)\\Z"
/* Checked before repeated letters are collapsed: the doubled letter is the root. */
#define RU_DOUBLED \
    "(?:об[оъь]?|за|на|по|вы|у|пере|недо|рас)?сс(?:ать|ал[а-я]*|ан[а-я]*|ыт|ышь|ым|ыте|ык[а-я]*|у|ут)\\Z"
#define RU_INSULTS \
    "(?:сук[аиуе](?:м[аи]?|х|и|й|ю|ми)?|суко[ию]|сучк[аиуе](?:м[аи]?|х|и|й|ю|ми)?|" \
    "сучко[ию]|суч(?:ар|он|ь)[а-я]*|сучен(?:ок|к[а-я]*|ыш[а-я]*)|сучии|" \
    "шлюх[а-я]*|шалав[а-я]*|ублюд[а-я]*|гавн[а-я]*)\\Z"
#define RU_SLURS "(?:п[ие]д[ао]р[а-я]*|пидер[а-я]*|пидр[а-я]*|педик[а-я]*|педераст[а-я]*)\\Z"
#define RU_ABBREVIATIONS "(?:нах|пох|пздц|хз|епта?)\\Z"

/* Transliterated Russian shares its letters with English, Spanish, pinyin and
   romaji, so these rules are narrower than the Cyrillic ones: the commonest
   root takes no one-letter consonant prefix and only its known endings. */
#define LAT_PREFIX \
    "(?:(?:nedo|pere|pod|raz|ras|bez|bes|pri|pro|dolbo|dolba|vy|ot|do|za|na|po|ob|ne|ni|ah|oh|vo|o|a|u|v|s){0,3})"
#define LAT_NARROW "(?:(?:nedo|pere|pod|raz|ras|bez|bes|pri|pro|vy|ot|do|za|na|po|ob|ne|ni|ah|oh|o|a){0,2})"
#define LAT_MAT \
    "(?:" LAT_NARROW "[hx]u(?:[yij](?:a|u|ya|yu|ami|e[tl][a-z]*|ne[a-z]*|nya[a-z]*|nyu|ni|lo[a-z]*|" \
    "[oe]v[a-z]*|ar[a-z]*|ach[a-z]*|ak[a-z]*|sos[a-z]*)?|" \
    "e(?:m|v[a-z]*|t[a-z]*|l[a-z]*|sos[a-z]*|nn[a-z]*)|ya[a-z]*|yu[a-z]*)|" \
    LAT_PREFIX "(?:p[ie]z(?:d|j|zh)[a-z]*|" \
    "(?:yeb|yob|eb|jeb|job)(?:at|al|an|nu|ni|uch|ut|et|em|is|os|la|lo|ly)[a-z]*|" \
    "(?:yeb|yob|eb|jeb|job)i|(?:dolbo|dolba)(?:eb|yeb|yob)[a-z]*))\\Z"
#define LAT_BLYA "(?:bl(?:ya|ja|ia)(?:d[a-z]*|t[a-z]*)?)\\Z"
#define LAT_VULGAR \
    LAT_PREFIX "(?:[hx]er(?:nya[a-z]*|ni|nyu|nyami|ov[a-z]*)|" \
    "g[ao]vn[a-z]*|dermo(?:v[a-z]*|ed[a-z]*)?|zhop[a-z]*|zalup[a-z]*|" \
    "g[ao]ndon[a-z]*|mudak[a-z]*|mudil[a-z]*)\\Z"
/* No prefix chain here: with one, an ordinary name such as Asuka would match. */
#define LAT_INSULTS "(?:suka|suki|cyk[auie]|suchka|shlyu[hx][a-z]*)\\Z"
#define LAT_SLURS "(?:p[ie]d[ao]r[a-z]*|pider[a-z]*|pidr[a-z]*|pederast[a-z]*)\\Z"
#define LAT_HER "(?:(?:na|ni|po|do|za|o|a)her(?:a|u|om)?|[xk]her|xer)\\Z"

/* Short, unmistakably masked spellings. Separators alone are joined separately. */
#define MASK_EN \
    "(?:f[*#•]{1,2}k|f[*#•]ck|fu[*#•]k|s[h*#•][i*#•]t|" \
    "b[i*#•]tch|c[u*#•]nt|a[*#•]{2}hole)\\Z"
#define MASK_RU "(?:бл[я*#•][дт*#•]?ь?|б[*#•]{3}ь|п[и*#•][з*#•][д*#•][а*#•]|х[у*#•][ияй*#•])\\Z"

enum {
    R_EN_ROOTS, R_EN_CONTROLLED, R_EN_SLURS, R_EN_ABBREVIATIONS,
    R_RU_MAT_ROOTS, R_RU_BLYA, R_RU_VULGAR_ROOTS, R_RU_DOUBLED, R_RU_INSULTS, R_RU_SLURS, R_RU_ABBREVIATIONS,
    R_LAT_MAT, R_LAT_BLYA, R_LAT_VULGAR, R_LAT_INSULTS, R_LAT_SLURS, R_LAT_HER,
    R_MASK_EN, R_MASK_RU,
    R_COUNT
};

static const struct {
    const char *name;
    const char *pattern;
} RULES[R_COUNT] = {
    [R_EN_ROOTS] = {"EN_ROOTS", EN_ROOTS},
    [R_EN_CONTROLLED] = {"EN_CONTROLLED", EN_CONTROLLED},
    [R_EN_SLURS] = {"EN_SLURS", EN_SLURS},
    [R_EN_ABBREVIATIONS] = {"EN_ABBREVIATIONS", EN_ABBREVIATIONS},
    [R_RU_MAT_ROOTS] = {"RU_MAT_ROOTS", RU_MAT_ROOTS},
    [R_RU_BLYA] = {"RU_BLYA", RU_BLYA},
    [R_RU_VULGAR_ROOTS] = {"RU_VULGAR_ROOTS", RU_VULGAR_ROOTS},
    [R_RU_DOUBLED] = {"RU_DOUBLED", RU_DOUBLED},
    [R_RU_INSULTS] = {"RU_INSULTS", RU_INSULTS},
    [R_RU_SLURS] = {"RU_SLURS", RU_SLURS},
    [R_RU_ABBREVIATIONS] = {"RU_ABBREVIATIONS", RU_ABBREVIATIONS},
    [R_LAT_MAT] = {"LAT_MAT", LAT_MAT},
    [R_LAT_BLYA] = {"LAT_BLYA", LAT_BLYA},
    [R_LAT_VULGAR] = {"LAT_VULGAR", LAT_VULGAR},
    [R_LAT_INSULTS] = {"LAT_INSULTS", LAT_INSULTS},
    [R_LAT_SLURS] = {"LAT_SLURS", LAT_SLURS},
    [R_LAT_HER] = {"LAT_HER", LAT_HER},
    [R_MASK_EN] = {"MASK_EN", MASK_EN},
    [R_MASK_RU] = {"MASK_RU", MASK_RU},
};

size_t mute_rule_count(void) { return R_COUNT; }
const char *mute_rule_name(size_t index) { return index < R_COUNT ? RULES[index].name : NULL; }
const char *mute_rule_pattern(size_t index) { return index < R_COUNT ? RULES[index].pattern : NULL; }

/* ---- letter tables ---- */

/* Visual similarity and phonetic transliteration are separate: Cyrillic р
   looks like p, but sounds like r. Combining the two indiscriminately creates
   many false positives in ordinary Russian. Digits live in their own tables:
   they are applied only to tokens that are clearly words (see make_keys). */
static const char *const EN_LOOKALIKES[] = {
    "а", "a", "е", "e", "о", "o", "р", "p", "с", "c", "у", "y",
    "х", "x", "к", "k", "м", "m", "т", "t", "в", "b", "н", "h",
    "і", "i", "ї", "i", "ј", "j", "ѕ", "s", "ӏ", "l", "ԁ", "d",
    "α", "a", "ο", "o", "ρ", "p", "κ", "k", "τ", "t", "χ", "x",
    "ι", "i", "ϲ", "c",
};
static const char *const EN_DIGITS[] = {
    "0", "o", "1", "i", "3", "e", "4", "a", "5", "s", "6", "b", "7", "t", "8", "b", "9", "g",
};
static const char *const RU_LOOKALIKES[] = {
    "a", "а", "c", "с", "e", "е", "h", "н", "k", "к", "m", "м",
    "o", "о", "p", "р", "t", "т", "x", "х", "y", "у", "b", "в",
    "i", "и", "j", "и", "s", "с", "ё", "е", "й", "и", "і", "и",
    "ї", "и", "α", "а", "ο", "о", "ρ", "р", "κ", "к", "τ", "т", "χ", "х",
};
static const char *const RU_DIGITS[] = {"0", "о", "1", "и", "3", "з", "4", "ч", "6", "б"};
static const char *const RU_SOUNDS[] = {
    "а", "a", "б", "b", "в", "v", "г", "g", "д", "d", "е", "e",
    "ё", "e", "ж", "zh", "з", "z", "и", "i", "й", "y", "к", "k",
    "л", "l", "м", "m", "н", "n", "о", "o", "п", "p", "р", "r",
    "с", "s", "т", "t", "у", "u", "ф", "f", "х", "h", "ц", "ts",
    "ч", "ch", "ш", "sh", "щ", "shch", "ъ", "", "ы", "y", "ь", "",
    "э", "e", "ю", "yu", "я", "ya",
};

enum { TABLE_SPAN = 0x600, TABLE_EN = 0, TABLE_RU = 1, TABLE_SOUNDS = 2, MAX_REPLACEMENT = 4, MAX_ENTRIES = 96 };

typedef struct {
    /* 0: the character stays; otherwise 1 + an index into `targets`. */
    uint8_t slot[TABLE_SPAN];
    mute_char targets[MAX_ENTRIES][MAX_REPLACEMENT];
    uint8_t lengths[MAX_ENTRIES];
    unsigned used;
} table;

/* [leet][kind] */
static table tables[2][3];

static void table_add(table *t, const char *const *pairs, size_t count)
{
    mute_text decoded = {0};
    for (size_t index = 0; index + 1 < count; index += 2) {
        mute_utf8_decode(pairs[index], strlen(pairs[index]), &decoded);
        mute_char source = decoded.data[0];
        mute_utf8_decode(pairs[index + 1], strlen(pairs[index + 1]), &decoded);
        if (source >= TABLE_SPAN || decoded.length > MAX_REPLACEMENT || t->used >= MAX_ENTRIES)
            abort();   /* a table edit that the fixed sizes above do not fit */
        unsigned entry = t->slot[source] ? (unsigned)t->slot[source] - 1 : t->used++;
        memcpy(t->targets[entry], decoded.data, decoded.length * sizeof(mute_char));
        t->lengths[entry] = (uint8_t)decoded.length;
        t->slot[source] = (uint8_t)(entry + 1);
    }
    mute_text_free(&decoded);
}

static void translate(const table *t, const mute_char *word, size_t length, mute_text *out)
{
    out->length = 0;
    mute_text_reserve(out, length * MAX_REPLACEMENT);
    for (size_t index = 0; index < length; index++) {
        mute_char c = word[index];
        unsigned slot = c < TABLE_SPAN ? t->slot[c] : 0;
        if (!slot) {
            out->data[out->length++] = c;
            continue;
        }
        for (unsigned unit = 0; unit < t->lengths[slot - 1]; unit++)
            out->data[out->length++] = t->targets[slot - 1][unit];
    }
}

/* ---- innocent words ---- */

typedef struct {
    mute_text *entries;   /* the whole words first, then the stems */
    size_t word_count, count;
} family;

static family en_innocent, ru_innocent, lat_innocent;

static void family_load(family *f, const char *const *words, size_t word_count,
                        const char *const *stems, size_t stem_count)
{
    f->word_count = word_count;
    f->count = word_count + stem_count;
    f->entries = mute_alloc(f->count * sizeof(mute_text));
    memset(f->entries, 0, f->count * sizeof(mute_text));
    for (size_t index = 0; index < f->count; index++) {
        const char *entry = index < word_count ? words[index] : stems[index - word_count];
        mute_utf8_decode(entry, strlen(entry), &f->entries[index]);
    }
}

static bool starts_with(const mute_char *text, size_t length, const mute_text *prefix)
{
    return length >= prefix->length
           && memcmp(text, prefix->data, prefix->length * sizeof(mute_char)) == 0;
}

/* A covered word is never a match. */
static bool family_covers(const family *f, const mute_char *key, size_t length)
{
    for (size_t index = 0; index < f->word_count; index++)
        if (mute_equal(key, length, f->entries[index].data, f->entries[index].length))
            return true;
    for (size_t index = f->word_count; index < f->count; index++)
        if (starts_with(key, length, &f->entries[index]))
            return true;
    return false;
}

/* Whether the letters so far are the beginning of a longer covered word. */
static bool family_may_complete(const family *f, const mute_char *key, size_t length)
{
    if (!length)
        return false;
    for (size_t index = 0; index < f->count; index++) {
        const mute_text *entry = &f->entries[index];
        if (entry->length > length && memcmp(entry->data, key, length * sizeof(mute_char)) == 0)
            return true;
    }
    return false;
}

/* ---- one-time setup ---- */

static mute_rx *compiled[R_COUNT];
static bool ready;

static void setup(void)
{
    if (ready)
        return;
    for (size_t rule = 0; rule < R_COUNT; rule++) {
        compiled[rule] = mute_rx_compile(RULES[rule].pattern);
        if (!compiled[rule])
            abort();   /* a built-in rule that does not compile is a build defect */
    }
    for (int leet = 0; leet < 2; leet++) {
        table_add(&tables[leet][TABLE_EN], EN_LOOKALIKES, COUNT(EN_LOOKALIKES));
        table_add(&tables[leet][TABLE_RU], RU_LOOKALIKES, COUNT(RU_LOOKALIKES));
        table_add(&tables[leet][TABLE_SOUNDS], RU_SOUNDS, COUNT(RU_SOUNDS));
    }
    table_add(&tables[1][TABLE_EN], EN_DIGITS, COUNT(EN_DIGITS));
    table_add(&tables[1][TABLE_RU], RU_DIGITS, COUNT(RU_DIGITS));
    table_add(&tables[1][TABLE_SOUNDS], EN_DIGITS, COUNT(EN_DIGITS));
    family_load(&en_innocent, MUTE_EN_WORDS, COUNT(MUTE_EN_WORDS), MUTE_EN_STEMS, COUNT(MUTE_EN_STEMS));
    family_load(&ru_innocent, MUTE_RU_WORDS, COUNT(MUTE_RU_WORDS), MUTE_RU_STEMS, COUNT(MUTE_RU_STEMS));
    family_load(&lat_innocent, MUTE_LAT_WORDS, COUNT(MUTE_LAT_WORDS), MUTE_LAT_STEMS, COUNT(MUTE_LAT_STEMS));
    ready = true;
}

static bool matches(int rule, const mute_text *text)
{
    return mute_rx_fullmatch(compiled[rule], text->data, text->length);
}

/* ---- configured words ---- */

typedef struct {
    mute_char *data;
    size_t length, order;
    const mute_match *match;
} key;

typedef struct {
    key *items;
    size_t count, capacity;
} keys;

static void keys_add(keys *set, const mute_text *text, const mute_match *match)
{
    if (set->count == set->capacity) {
        set->capacity = set->capacity ? set->capacity * 2 : 16;
        set->items = mute_realloc(set->items, set->capacity * sizeof(key));
    }
    key *added = &set->items[set->count];
    added->data = mute_alloc(text->length * sizeof(mute_char));
    memcpy(added->data, text->data, text->length * sizeof(mute_char));
    added->length = text->length;
    added->order = set->count++;
    added->match = match;
}

static int key_order(const void *left, const void *right)
{
    const key *a = left, *b = right;
    int order = mute_compare(a->data, a->length, b->data, b->length);
    return order ? order : (a->order < b->order ? -1 : a->order > b->order);
}

/* Sort for lookup. Of equal keys the one added last stays, as in a dict. */
static void keys_finish(keys *set)
{
    if (!set->count)
        return;
    qsort(set->items, set->count, sizeof(key), key_order);
    size_t kept = 0;
    for (size_t index = 0; index < set->count; index++) {
        key *item = &set->items[index];
        if (kept && mute_equal(set->items[kept - 1].data, set->items[kept - 1].length, item->data, item->length)) {
            free(set->items[kept - 1].data);
            set->items[kept - 1] = *item;
        } else {
            set->items[kept++] = *item;
        }
    }
    set->count = kept;
}

static const key *keys_find(const keys *set, const mute_char *text, size_t length)
{
    size_t low = 0, high = set->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        int order = mute_compare(set->items[middle].data, set->items[middle].length, text, length);
        if (!order)
            return &set->items[middle];
        if (order < 0)
            low = middle + 1;
        else
            high = middle;
    }
    return NULL;
}

static void keys_free(keys *set)
{
    for (size_t index = 0; index < set->count; index++)
        free(set->items[index].data);
    free(set->items);
    memset(set, 0, sizeof(*set));
}

/* ---- the detector ---- */

typedef struct {
    size_t start, end;
} span;

struct mute_detector {
    bool filter_en, filter_ru, filter_abbreviations;
    keys allow, extra, stems;
    size_t *stem_lengths;
    size_t stem_length_count;
    /* Scratch, reused between calls so that typing allocates nothing. */
    mute_text prepared, normalized, folded;
    mute_text en, ru, phonetic, shortened;
    mute_text joined, extended;
    span *pieces;
    size_t piece_count, piece_capacity;
};

static bool is_dollar_or_at(mute_char c) { return c == '$' || c == '@'; }

static void prepare(const mute_char *text, size_t length, mute_text *normalized, mute_text *folded, mute_text *out)
{
    /* Slice before normalization: even hostile input cannot make this call
       normalize an unbounded document. Character expansion is bounded by Unicode. */
    size_t offset = length > MUTE_MAX_SCAN_CHARS ? length - MUTE_MAX_SCAN_CHARS : 0;
    const mute_char *source = text + offset;
    size_t count = length - offset;
    if (offset && mute_isalnum(text[offset - 1]) && count && mute_isalnum(source[0])) {
        size_t boundary = 0;
        while (boundary < count && mute_isalnum(source[boundary]))
            boundary++;
        source += boundary;
        count -= boundary;
    }
    mute_nfkc(source, count, normalized);
    mute_casefold(normalized->data, normalized->length, folded);
    size_t kept = 0;
    for (size_t index = 0; index < folded->length; index++) {
        unsigned category = mute_category(folded->data[index]);
        if (category != MUTE_CF && category != MUTE_MN && category != MUTE_ME)
            folded->data[kept++] = folded->data[index];
    }
    folded->length = kept;

    const mute_char *in = folded->data;
    size_t total = folded->length, index = 0;
    out->length = 0;
    mute_text_reserve(out, total + 1);
    while (index < total) {
        mute_char c = in[index];
        if (is_dollar_or_at(c)) {
            /* "$" and "@" mask letters at either edge of a word ("$hit",
               "a$$", "@$$hole"): a run of them next to a letter is letters. */
            size_t end = index;
            while (end < total && is_dollar_or_at(in[end]))
                end++;
            bool masked = (out->length && mute_isalnum(out->data[out->length - 1]))
                          || (end < total && mute_isalnum(in[end]));
            for (; index < end; index++)
                out->data[out->length++] = masked ? (in[index] == '$' ? 's' : 'a') : in[index];
            continue;
        }
        if ((c == '!' || c == '|') && out->length && mute_isalnum(out->data[out->length - 1])
                && index + 1 < total && mute_isalnum(in[index + 1])) {
            /* Punctuation everywhere except inside a word ("sh!t"). */
            c = 'i';
        }
        out->data[out->length++] = c;
        index++;
    }
}

void mute_prepare(const mute_char *text, size_t length, mute_text *out)
{
    mute_text normalized = {0}, folded = {0};
    prepare(text, length, &normalized, &folded, out);
    mute_text_free(&normalized);
    mute_text_free(&folded);
}

/* Collapse every run of a repeated character: "fuuuck" and "ebbing" alike. */
static void squash(const mute_text *word, mute_text *out)
{
    out->length = 0;
    mute_text_reserve(out, word->length);
    for (size_t index = 0; index < word->length; index++)
        if (!index || word->data[index] != word->data[index - 1])
            out->data[out->length++] = word->data[index];
}

/* Undo emphasis ("suuuka") but keep an ordinary doubled letter ("ebbing"). */
static void unstretch(const mute_text *word, mute_text *out)
{
    out->length = 0;
    mute_text_reserve(out, word->length);
    size_t index = 0;
    while (index < word->length) {
        size_t end = index;
        while (end < word->length && word->data[end] == word->data[index])
            end++;
        size_t keep = end - index >= 3 ? 1 : end - index;
        for (size_t copy = 0; copy < keep; copy++)
            out->data[out->length++] = word->data[index];
        index = end;
    }
}

/* Whether digits in this token may be read as disguised letters. */
static bool is_leet(const mute_char *word, size_t length)
{
    size_t digits = 0, letters = 0;
    for (size_t index = 0; index < length; index++) {
        digits += mute_isdigit(word[index]);
        letters += mute_isalpha(word[index]);
    }
    return !digits || (letters >= MUTE_MIN_LEET_LETTERS && letters > digits);
}

static bool has_cyrillic(const mute_char *word, size_t length)
{
    for (size_t index = 0; index < length; index++)
        if ((word[index] >= 0x430 && word[index] <= 0x44F) || word[index] == 0x451)   /* [а-яё] */
            return true;
    return false;
}

static bool has_latin(const mute_char *word, size_t length)
{
    for (size_t index = 0; index < length; index++)
        if (word[index] >= 'a' && word[index] <= 'z')
            return true;
    return false;
}

static void make_keys(mute_detector *d, const mute_char *word, size_t length, bool leet)
{
    translate(&tables[leet][TABLE_EN], word, length, &d->en);
    translate(&tables[leet][TABLE_RU], word, length, &d->ru);
    translate(&tables[leet][TABLE_SOUNDS], word, length, &d->phonetic);
}

/* A configured word is always reachable exactly as written. Its digits are
   also read as letters only when typed text would be read that way. */
static void add_configured(mute_detector *d, keys *target, const mute_text *prepared, const mute_match *match)
{
    bool leet = is_leet(prepared->data, prepared->length);
    for (int pass = 0; pass <= (leet ? 1 : 0); pass++) {
        make_keys(d, prepared->data, prepared->length, pass == 1);
        keys_add(target, &d->en, match);
        keys_add(target, &d->ru, match);
        keys_add(target, &d->phonetic, match);
    }
}

size_t mute_stem_of(const mute_char *word, size_t length, size_t *start)
{
    size_t first = 0;
    while (first < length && mute_isspace(word[first]))
        first++;
    while (length > first && mute_isspace(word[length - 1]))
        length--;
    if (length == first || word[length - 1] != '*')
        return 0;
    size_t stem = length - first - 1;
    if (stem < MUTE_MIN_STEM_CHARS)
        return 0;
    for (size_t index = first; index < first + stem; index++)
        if (word[index] == '*')
            return 0;
    if (start)
        *start = first;
    return stem;
}

static int size_order(const void *left, const void *right)
{
    size_t a = *(const size_t *)left, b = *(const size_t *)right;
    return a < b ? -1 : a > b;
}

mute_detector *mute_detector_new(const mute_detector_options *options)
{
    setup();
    mute_detector *d = mute_alloc(sizeof(*d));
    memset(d, 0, sizeof(*d));
    d->filter_en = options->filter_en;
    d->filter_ru = options->filter_ru;
    d->filter_abbreviations = options->filter_abbreviations;
    mute_text word = {0}, prepared = {0};
    for (size_t index = 0; index < options->allow_count; index++) {
        mute_utf8_decode(options->allow_words[index], strlen(options->allow_words[index]), &word);
        prepare(word.data, word.length, &d->normalized, &d->folded, &prepared);
        if (prepared.length && prepared.length <= MUTE_MAX_TOKEN_CHARS)
            add_configured(d, &d->allow, &prepared, NULL);
    }
    for (size_t index = 0; index < options->extra_count; index++) {
        mute_utf8_decode(options->extra_words[index], strlen(options->extra_words[index]), &word);
        size_t start = 0, stem = mute_stem_of(word.data, word.length, &start);
        if (stem)
            prepare(word.data + start, stem, &d->normalized, &d->folded, &prepared);
        else
            prepare(word.data, word.length, &d->normalized, &d->folded, &prepared);
        if (prepared.length && prepared.length <= MUTE_MAX_TOKEN_CHARS) {
            const mute_match *match = has_cyrillic(prepared.data, prepared.length) ? &CUSTOM_RU : &CUSTOM_EN;
            add_configured(d, stem ? &d->stems : &d->extra, &prepared, match);
        }
    }
    mute_text_free(&word);
    mute_text_free(&prepared);
    keys_finish(&d->allow);
    keys_finish(&d->extra);
    keys_finish(&d->stems);
    if (d->stems.count) {
        d->stem_lengths = mute_alloc(d->stems.count * sizeof(size_t));
        for (size_t index = 0; index < d->stems.count; index++)
            d->stem_lengths[index] = d->stems.items[index].length;
        qsort(d->stem_lengths, d->stems.count, sizeof(size_t), size_order);
        for (size_t index = 0; index < d->stems.count; index++)
            if (!index || d->stem_lengths[index] != d->stem_lengths[d->stem_length_count - 1])
                d->stem_lengths[d->stem_length_count++] = d->stem_lengths[index];
    }
    return d;
}

void mute_detector_free(mute_detector *d)
{
    if (!d)
        return;
    keys_free(&d->allow);
    keys_free(&d->extra);
    keys_free(&d->stems);
    free(d->stem_lengths);
    mute_text *scratch[] = {&d->prepared, &d->normalized, &d->folded, &d->en, &d->ru, &d->phonetic,
                            &d->shortened, &d->joined, &d->extended};
    for (size_t index = 0; index < COUNT(scratch); index++)
        mute_text_free(scratch[index]);
    free(d->pieces);
    free(d);
}

static const mute_match *custom(const mute_detector *d, const mute_text *candidate)
{
    const key *found = keys_find(&d->extra, candidate->data, candidate->length);
    for (size_t index = 0; !found && index < d->stem_length_count; index++) {
        if (d->stem_lengths[index] > candidate->length)
            break;
        found = keys_find(&d->stems, candidate->data, d->stem_lengths[index]);
    }
    if (found && (found->match == &CUSTOM_EN ? d->filter_en : d->filter_ru))
        return found->match;
    return NULL;
}

static const mute_match *check_word(mute_detector *d, const mute_char *word, size_t length)
{
    if (!length || length > MUTE_MAX_TOKEN_CHARS)
        return NULL;
    bool leet = is_leet(word, length);
    make_keys(d, word, length, leet);
    const mute_text *candidates[] = {&d->en, &d->ru, &d->phonetic};
    for (size_t index = 0; index < COUNT(candidates); index++)
        if (keys_find(&d->allow, candidates[index]->data, candidates[index]->length))
            return NULL;
    for (size_t index = 0; index < COUNT(candidates); index++) {
        const mute_match *match = custom(d, candidates[index]);
        if (match)
            return match;
    }
    if (!leet) {
        /* A number, a model name or an identifier: not a disguised word. */
        return NULL;
    }
    bool cyrillic = has_cyrillic(word, length), latin = has_latin(word, length);
    /* A purely Cyrillic word is Russian. Reading it as English look-alike
       letters turns "соскучился" into an English vulgarity. */
    if (d->filter_en && latin && !family_covers(&en_innocent, d->en.data, d->en.length)) {
        squash(&d->en, &d->shortened);
        if (matches(R_EN_ROOTS, &d->en) || matches(R_EN_ROOTS, &d->shortened) || matches(R_EN_CONTROLLED, &d->en))
            return &EN_STRONG;
        if (matches(R_EN_SLURS, &d->en) || matches(R_EN_SLURS, &d->shortened))
            return &EN_SLUR;
        if (d->filter_abbreviations && matches(R_EN_ABBREVIATIONS, &d->en))
            return &EN_SHORT;
    }
    if (!d->filter_ru)
        return NULL;
    if (cyrillic) {
        /* Pure Latin text takes the phonetic path below. Applying the visual
           Cyrillic alphabet to every English word turns "spake" into a
           Russian vulgarity. */
        if (family_covers(&ru_innocent, d->ru.data, d->ru.length))
            return NULL;
        squash(&d->ru, &d->shortened);
        if (matches(R_RU_MAT_ROOTS, &d->shortened) || matches(R_RU_BLYA, &d->shortened))
            return &RU_MAT;
        if (matches(R_RU_VULGAR_ROOTS, &d->shortened) || matches(R_RU_INSULTS, &d->shortened)
                || matches(R_RU_DOUBLED, &d->ru))
            return &RU_VULGAR;
        if (matches(R_RU_SLURS, &d->shortened))
            return &RU_SLUR;
        if (d->filter_abbreviations && matches(R_RU_ABBREVIATIONS, &d->ru))
            return &RU_SHORT;
    }
    if (latin) {
        /* Transliteration is for Latin typing. Spelling a purely Cyrillic
           word out in Latin letters ("ш" as "sh") invents roots it does not
           contain: "высшую" would read as a prefix chain plus a vulgarity. */
        if (family_covers(&lat_innocent, d->phonetic.data, d->phonetic.length))
            return NULL;
        unstretch(&d->phonetic, &d->shortened);
        const mute_text *sounds = &d->shortened;
        if (matches(R_LAT_MAT, sounds) || matches(R_LAT_BLYA, sounds))
            return &RU_MAT;
        static const mute_char her[] = {'h', 'e', 'r'};
        if (matches(R_LAT_VULGAR, sounds) || matches(R_LAT_INSULTS, sounds) || matches(R_LAT_HER, sounds)
                || (cyrillic && mute_equal(sounds->data, sounds->length, her, 3)))
            return &RU_VULGAR;
        if (matches(R_LAT_SLURS, sounds))
            return &RU_SLUR;
    }
    return NULL;
}

/* Whether a typed token is still the beginning of a known innocent word. */
static bool may_complete(mute_detector *d, const mute_char *word, size_t length)
{
    make_keys(d, word, length, is_leet(word, length));
    /* The same alphabets as in check_word: a Cyrillic word is not compared
       with English or transliterated entries. */
    if (has_cyrillic(word, length) && family_may_complete(&ru_innocent, d->ru.data, d->ru.length))
        return true;
    return has_latin(word, length)
           && (family_may_complete(&en_innocent, d->en.data, d->en.length)
               || family_may_complete(&lat_innocent, d->phonetic.data, d->phonetic.length));
}

static bool is_join_separator(mute_char c)
{
    return c == ' ' || c == '.' || c == '_' || c == '-' || c == '*' || c == 0xB7 || c == 0x2022
           || c == '/' || c == '\\' || c == '~' || c == '\t';
}

static bool is_trimmed(mute_char c)
{
    return c < 0x80 && c && strchr(".,!?;:()[]{}<>\"'`~_-\\/", (int)c);
}

static const mute_match *detect_prepared(mute_detector *d, const mute_char *text, size_t length)
{
    /* Check each printable token first, so a sentence never needs an
       unbounded number of overlapping punctuation combinations. */
    d->piece_count = 0;
    for (size_t index = 0; index < length;) {
        if (!mute_isalnum(text[index])) {
            index++;
            continue;
        }
        size_t start = index;
        while (index < length && mute_isalnum(text[index]))
            index++;
        if (d->piece_count == d->piece_capacity) {
            d->piece_capacity = d->piece_capacity ? d->piece_capacity * 2 : 16;
            d->pieces = mute_realloc(d->pieces, d->piece_capacity * sizeof(span));
        }
        d->pieces[d->piece_count++] = (span){start, index};
    }
    for (size_t piece = 0; piece < d->piece_count; piece++) {
        const mute_match *match = check_word(d, text + d->pieces[piece].start,
                                             d->pieces[piece].end - d->pieces[piece].start);
        if (match)
            return match;
    }
    for (size_t first = 0; first < d->piece_count; first++) {
        span previous = d->pieces[first];
        mute_text_assign(&d->joined, text + previous.start, previous.end - previous.start);
        bool all_single = d->joined.length == 1;
        for (size_t next = first + 1; next < d->piece_count && next < first + MUTE_MAX_JOIN_PIECES; next++) {
            span following = d->pieces[next];
            size_t gap = following.start - previous.end, chunk = following.end - following.start;
            all_single = all_single && chunk == 1;
            bool joinable = gap && gap <= 3, spaced = false;
            for (size_t index = previous.end; joinable && index < following.start; index++) {
                joinable = is_join_separator(text[index]);
                spaced = spaced || mute_isspace(text[index]);
            }
            if (!joinable || (spaced && !all_single) || d->joined.length + chunk > MUTE_MAX_TOKEN_CHARS)
                break;
            mute_text_append(&d->joined, text + following.start, chunk);
            const mute_match *match = check_word(d, d->joined.data, d->joined.length);
            if (match)
                return match;
            previous = following;
        }
    }
    /* Preserve asterisks for deliberately masked spellings. Bounded,
       whitespace-separated chunks also tolerate surrounding punctuation. */
    for (size_t index = 0; index < length;) {
        if (mute_isspace(text[index])) {
            index++;
            continue;
        }
        size_t start = index;
        while (index < length && !mute_isspace(text[index]))
            index++;
        size_t end = index;
        while (start < end && is_trimmed(text[start]))
            start++;
        while (end > start && is_trimmed(text[end - 1]))
            end--;
        if (keys_find(&d->allow, text + start, end - start) || end - start > MUTE_MAX_TOKEN_CHARS)
            continue;
        if (d->filter_en && mute_rx_fullmatch(compiled[R_MASK_EN], text + start, end - start))
            return &EN_STRONG;
        if (d->filter_ru && mute_rx_fullmatch(compiled[R_MASK_RU], text + start, end - start))
            return &RU_MAT;
    }
    return NULL;
}

const mute_match *mute_detector_detect(mute_detector *d, const mute_char *text, size_t length)
{
    if (!length || !(d->filter_en || d->filter_ru))
        return NULL;
    prepare(text, length, &d->normalized, &d->folded, &d->prepared);
    return detect_prepared(d, d->prepared.data, d->prepared.length);
}

const mute_match *mute_detector_typing(mute_detector *d, const mute_char *text, size_t length)
{
    const mute_match *match = mute_detector_detect(d, text, length);
    if (!match)
        return NULL;
    /* mute_detector_detect left the prepared text in the scratch buffer. */
    const mute_text *prepared = &d->prepared;
    if (!prepared->length || !mute_isalnum(prepared->data[prepared->length - 1])) {
        /* Punctuation already closed the word; nothing can extend it. */
        return match;
    }
    /* Only a word that matches on its own can still become an innocent word.
       A match spelled across separators ("f.u.c.k") has no such reading. */
    size_t start = prepared->length;
    while (start && mute_isalnum(prepared->data[start - 1]))
        start--;
    if (check_word(d, prepared->data + start, prepared->length - start)
            && may_complete(d, prepared->data + start, prepared->length - start))
        return NULL;
    /* Letters no rule names as a specific ending. A match that survives two
       of them accepts any continuation, so more typing cannot make the word
       innocent. The Cyrillic ones also stay single neutral letters when
       transliterated. */
    static const mute_char latin_probes[] = {'q', 'x', 'j'};
    static const mute_char cyrillic_probes[] = {0x444, 0x433, 0x431};   /* ф г б */
    mute_char last = prepared->data[prepared->length - 1];
    const mute_char *probes = ((last >= 0x430 && last <= 0x44F) || last == 0x451) ? cyrillic_probes : latin_probes;
    unsigned tried = 0;
    for (unsigned index = 0; index < 3 && tried < 2; index++) {
        if (probes[index] == last)
            continue;
        tried++;
        mute_text_assign(&d->extended, prepared->data, prepared->length);
        mute_text_push(&d->extended, probes[index]);
        if (!detect_prepared(d, d->extended.data, d->extended.length))
            return NULL;
    }
    return match;
}
