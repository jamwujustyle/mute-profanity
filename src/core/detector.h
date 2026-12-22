/* Small, offline Russian/English profanity filter.

   A deliberately authored lexicon and morphology matcher, not a language
   model. It cannot determine intent or promise a measured recall percentage.
   A detector holds rules and configured words, never previously checked text.

   Work is bounded to the final 1,024 input characters, 128 characters per
   token and six adjacent pieces for punctuation disguises. Matching uses
   NFKC/casefold, removes invisible format and combining characters,
   recognises common visual substitutions and leetspeak, and checks a second,
   phonetic Russian transliteration.

   Three precision rules keep ordinary typing quiet:

   - A number is never a word. Digits stand in for letters only inside a token
     with at least three real letters and more letters than digits, so "sh1t"
     matches while "455", "a55" and "eb1" do not.
   - English rules need at least one Latin letter. A purely Cyrillic word is
     not read as an English look-alike.
   - mute_detector_typing answers for a word that is still being typed. It
     reports a match only once no further letters could turn the word into an
     innocent one; everything else waits for the word boundary. */
#ifndef MUTE_DETECTOR_H
#define MUTE_DETECTOR_H

#include "unicode.h"

enum {
    MUTE_MAX_SCAN_CHARS = 1024,
    MUTE_MAX_TOKEN_CHARS = 128,
    MUTE_MAX_JOIN_PIECES = 6,
    MUTE_MIN_LEET_LETTERS = 3,
    MUTE_MIN_STEM_CHARS = 3
};

/* A decision, with no copy of the typed text. */
typedef struct {
    const char *language;
    const char *category;
    const char *rule_id;
    bool dictionary;   /* from a word-list file; `language` is then the file's name */
    bool stem;         /* a word-list entry written as "stem*" */
} mute_match;

typedef struct {
    bool filter_en, filter_ru, filter_abbreviations;
    /* Whole-word exceptions and whole-word additions ("stem*" for a stem),
       as UTF-8; plain text, never regular expressions. */
    const char *const *allow_words;
    size_t allow_count;
    const char *const *extra_words;
    size_t extra_count;
} mute_detector_options;

typedef struct mute_detector mute_detector;

mute_detector *mute_detector_new(const mute_detector_options *options);
void mute_detector_free(mute_detector *detector);

/* The first detected category, or NULL. The text is not retained. */
const mute_match *mute_detector_detect(mute_detector *detector, const mute_char *text, size_t length);
/* A word with no boundary yet: only a settled match is reported. */
const mute_match *mute_detector_typing(mute_detector *detector, const mute_char *text, size_t length);

/* The beginning named by a blocked word written as "darn*": its length in
   `word` after trimming, or 0 when the word is not a stem. `start` receives
   where the stem begins. */
size_t mute_stem_of(const mute_char *word, size_t length, size_t *start);

/* For checks: the text as the rules read it, and the rule sources. */
void mute_prepare(const mute_char *text, size_t length, mute_text *out);
size_t mute_rule_count(void);
const char *mute_rule_name(size_t index);
const char *mute_rule_pattern(size_t index);

#endif
