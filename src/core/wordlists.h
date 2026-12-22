/* Small word lists for additional languages and vocabulary.

   Files contain one word per line, with an optional trailing "*" for a stem.
   Matching uses Unicode normalization and case folding while preserving
   accents. Missing or malformed files never make detection fail, and the
   diagnostics name files and line numbers, never typed text. */
#ifndef MUTE_WORDLISTS_H
#define MUTE_WORDLISTS_H

#include "detector.h"

enum {
    MUTE_WORDLIST_MAX_FILE_BYTES = 1024 * 1024,
    MUTE_WORDLIST_MAX_ENTRIES = 50000,
    MUTE_WORDLIST_MAX_DIAGNOSTICS = 100
};

typedef struct mute_wordlists mute_wordlists;

mute_wordlists *mute_wordlists_new(const char *directory);
void mute_wordlists_free(mute_wordlists *lists);

/* Replace the current rules from the "*.txt" files in the directory.
   Returns the number of diagnostics for skipped input. */
size_t mute_wordlists_reload(mute_wordlists *lists);
size_t mute_wordlists_error_count(const mute_wordlists *lists);
const char *mute_wordlists_error(const mute_wordlists *lists, size_t index);
size_t mute_wordlists_entry_count(const mute_wordlists *lists);

/* Find a custom word, respecting word boundaries. Exact words never match
   inside a longer word; a stem does so explicitly. */
const mute_match *mute_wordlists_detect(mute_wordlists *lists, const mute_char *text, size_t length);
/* A word that is still being typed: a stem is reported at once, an exact
   word waits for its boundary. */
const mute_match *mute_wordlists_typing(mute_wordlists *lists, const mute_char *text, size_t length);

/* NFKC, case folding, NFKC: how both rules and input are compared. */
void mute_wordlists_normalize(const mute_char *text, size_t length, mute_text *scratch, mute_text *out);

#endif
