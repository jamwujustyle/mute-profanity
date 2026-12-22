/* Display-independent matching, composition and cooldown logic.

   Only the current word is retained. This is what the input engines and the
   word check in Settings share on every platform. */
#ifndef MUTE_MATCHER_H
#define MUTE_MATCHER_H

#include "config.h"
#include "detector.h"
#include "wordlists.h"

enum { MUTE_MAX_COMPOSITION = 128 };

/* NFKC and case folding, with punctuation and symbols trimmed from both ends. */
void mute_allow_key(const mute_char *text, size_t length, mute_text *scratch, mute_text *out);

typedef struct mute_matcher mute_matcher;

/* `lists` may be NULL; it is borrowed and must outlive the matcher. */
mute_matcher *mute_matcher_new(const mute_settings *settings, mute_wordlists *lists);
void mute_matcher_free(mute_matcher *matcher);

/* Judge finished text: a word followed by a boundary, or a preview. */
const mute_match *mute_matcher_detect(mute_matcher *matcher, const mute_char *text, size_t length);
/* Judge a word that is still being typed, for the immediate reaction. Only a
   settled match is reported; anything more letters could still turn into an
   ordinary or explicitly allowed word waits for its boundary. */
const mute_match *mute_matcher_typing(mute_matcher *matcher, const mute_char *text, size_t length);
/* An explicit whole-word exception may be completed before judging it. */
bool mute_matcher_allows_completion(mute_matcher *matcher, const mute_char *text, size_t length);
/* Length of the shortest tail of `text` that is still a match. Erasing only
   this tail keeps the innocent words typed before it in the same run. */
size_t mute_matcher_offending_length(mute_matcher *matcher, const mute_char *text, size_t length);

/* What the rules do with a piece of text, for the word checks. */
typedef struct {
    const mute_match *match;
    bool immediate;
} mute_verdict;

mute_verdict mute_judge(mute_matcher *matcher, const mute_settings *settings, const mute_char *text, size_t length);

/* One shared penalty across the English and Russian engines, reset after
   five minutes without a reaction. Times are seconds on a monotonic clock. */
typedef struct {
    double until, last_hit;
    int strikes;
} mute_cooldown;

double mute_monotonic(void);
double mute_wall_clock(void);   /* seconds since the epoch */
void mute_cooldown_init(mute_cooldown *cooldown);
double mute_cooldown_remaining(const mute_cooldown *cooldown, double now);
/* Start a penalty and return its length in seconds. */
int mute_cooldown_hit(mute_cooldown *cooldown, const mute_settings *settings, double now);
void mute_cooldown_cancel(mute_cooldown *cooldown);

/* The word being typed. */
typedef struct {
    mute_text text;
    size_t cursor;
} mute_composition;

void mute_composition_clear(mute_composition *composition);
void mute_composition_free(mute_composition *composition);
/* False, changing nothing, when the text would pass MUTE_MAX_COMPOSITION. */
bool mute_composition_insert(mute_composition *composition, const mute_char *text, size_t length);
void mute_composition_backspace(mute_composition *composition);
void mute_composition_delete(mute_composition *composition);

#endif
