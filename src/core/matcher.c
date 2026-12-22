#define _POSIX_C_SOURCE 200809L

#include "matcher.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

typedef struct {
    mute_char *text;
    size_t length;
} word;

struct mute_matcher {
    word *allowed;            /* sorted, unique */
    size_t allowed_count;
    mute_detector *builtin;
    mute_wordlists *lists;
    mute_text key, scratch;
};

void mute_allow_key(const mute_char *text, size_t length, mute_text *scratch, mute_text *out)
{
    mute_nfkc(text, length, scratch);
    mute_casefold(scratch->data, scratch->length, out);
    size_t start = 0, end = out->length;
    while (start < end && mute_is_punctuation_or_symbol(out->data[start]))
        start++;
    while (end > start && mute_is_punctuation_or_symbol(out->data[end - 1]))
        end--;
    if (start)
        memmove(out->data, out->data + start, (end - start) * sizeof(mute_char));
    out->length = end - start;
}

static int word_order(const void *left, const void *right)
{
    const word *a = left, *b = right;
    return mute_compare(a->text, a->length, b->text, b->length);
}

mute_matcher *mute_matcher_new(const mute_settings *settings, mute_wordlists *lists)
{
    mute_matcher *matcher = mute_alloc(sizeof(*matcher));
    memset(matcher, 0, sizeof(*matcher));
    matcher->lists = lists;
    mute_detector_options options = {
        .filter_en = settings->filter_en, .filter_ru = settings->filter_ru,
        .filter_abbreviations = settings->filter_abbreviations,
        .allow_words = (const char *const *)settings->allow_words, .allow_count = settings->allow_count,
        .extra_words = (const char *const *)settings->extra_words, .extra_count = settings->extra_count,
    };
    matcher->builtin = mute_detector_new(&options);
    if (settings->allow_count) {
        matcher->allowed = mute_alloc(settings->allow_count * sizeof(word));
        mute_text decoded = {0};
        for (size_t index = 0; index < settings->allow_count; index++) {
            mute_utf8_decode(settings->allow_words[index], strlen(settings->allow_words[index]), &decoded);
            mute_allow_key(decoded.data, decoded.length, &matcher->scratch, &matcher->key);
            word *added = &matcher->allowed[matcher->allowed_count++];
            added->length = matcher->key.length;
            added->text = mute_alloc((added->length + 1) * sizeof(mute_char));
            if (added->length)
                memcpy(added->text, matcher->key.data, added->length * sizeof(mute_char));
        }
        mute_text_free(&decoded);
        qsort(matcher->allowed, matcher->allowed_count, sizeof(word), word_order);
        size_t kept = 1;
        for (size_t index = 1; index < matcher->allowed_count; index++) {
            word *item = &matcher->allowed[index], *last = &matcher->allowed[kept - 1];
            if (mute_equal(last->text, last->length, item->text, item->length))
                free(item->text);
            else
                matcher->allowed[kept++] = *item;
        }
        matcher->allowed_count = kept;
    }
    return matcher;
}

void mute_matcher_free(mute_matcher *matcher)
{
    if (!matcher)
        return;
    for (size_t index = 0; index < matcher->allowed_count; index++)
        free(matcher->allowed[index].text);
    free(matcher->allowed);
    mute_detector_free(matcher->builtin);
    mute_text_free(&matcher->key);
    mute_text_free(&matcher->scratch);
    free(matcher);
}

/* The first allowed word that is not below the key of `text`; the key is left in matcher->key. */
static size_t allowed_position(mute_matcher *matcher, const mute_char *text, size_t length)
{
    mute_allow_key(text, length, &matcher->scratch, &matcher->key);
    size_t low = 0, high = matcher->allowed_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (mute_compare(matcher->allowed[middle].text, matcher->allowed[middle].length,
                         matcher->key.data, matcher->key.length) < 0)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}

static bool is_allowed(mute_matcher *matcher, const mute_char *text, size_t length)
{
    size_t position = allowed_position(matcher, text, length);
    return position < matcher->allowed_count
           && mute_equal(matcher->allowed[position].text, matcher->allowed[position].length,
                         matcher->key.data, matcher->key.length);
}

bool mute_matcher_allows_completion(mute_matcher *matcher, const mute_char *text, size_t length)
{
    /* Binary search avoids a second large prefix dictionary in memory. The
       completed-word check still rejects a prohibited standalone prefix. */
    size_t position = allowed_position(matcher, text, length);
    const mute_text *key = &matcher->key;
    return key->length && position < matcher->allowed_count
           && matcher->allowed[position].length >= key->length
           && !memcmp(matcher->allowed[position].text, key->data, key->length * sizeof(mute_char));
}

const mute_match *mute_matcher_detect(mute_matcher *matcher, const mute_char *text, size_t length)
{
    if (is_allowed(matcher, text, length))
        return NULL;
    const mute_match *match = mute_detector_detect(matcher->builtin, text, length);
    if (!match && matcher->lists)
        match = mute_wordlists_detect(matcher->lists, text, length);
    return match;
}

const mute_match *mute_matcher_typing(mute_matcher *matcher, const mute_char *text, size_t length)
{
    if (is_allowed(matcher, text, length) || mute_matcher_allows_completion(matcher, text, length))
        return NULL;
    const mute_match *match = mute_detector_typing(matcher->builtin, text, length);
    if (!match && matcher->lists)
        match = mute_wordlists_typing(matcher->lists, text, length);
    return match;
}

size_t mute_matcher_offending_length(mute_matcher *matcher, const mute_char *text, size_t length)
{
    size_t tried = 0;
    for (size_t index = length; index-- > 1 && tried < MUTE_MAX_COMPOSITION;) {
        if (!mute_isalnum(text[index]) || mute_isalnum(text[index - 1]))
            continue;
        tried++;
        if (mute_matcher_detect(matcher, text + index, length - index))
            return length - index;
    }
    return length;
}

mute_verdict mute_judge(mute_matcher *matcher, const mute_settings *settings, const mute_char *text, size_t length)
{
    mute_verdict verdict = {mute_matcher_detect(matcher, text, length), false};
    verdict.immediate = verdict.match && settings->instant_trigger
                        && mute_matcher_typing(matcher, text, length) != NULL;
    return verdict;
}

/* ---- clocks and the cooldown ---- */

double mute_monotonic(void)
{
#ifdef _WIN32
    return (double)GetTickCount64() / 1000.0;
#else
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
#endif
}

double mute_wall_clock(void)
{
#ifdef _WIN32
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    unsigned long long ticks = ((unsigned long long)time.dwHighDateTime << 32) | time.dwLowDateTime;
    return (double)(ticks - 116444736000000000ULL) / 1e7;
#else
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
#endif
}

void mute_cooldown_init(mute_cooldown *cooldown)
{
    cooldown->until = 0;
    cooldown->last_hit = -INFINITY;
    cooldown->strikes = 0;
}

double mute_cooldown_remaining(const mute_cooldown *cooldown, double now)
{
    return cooldown->until > now ? cooldown->until - now : 0;
}

int mute_cooldown_hit(mute_cooldown *cooldown, const mute_settings *settings, double now)
{
    cooldown->strikes = now - cooldown->last_hit < 300 ? cooldown->strikes + 1 : 1;
    cooldown->last_hit = now;
    int doublings = cooldown->strikes - 1 < 4 ? cooldown->strikes - 1 : 4;
    int duration = settings->cooldown_seconds * (settings->escalate ? 1 << doublings : 1);
    if (duration > 60)
        duration = 60;
    cooldown->until = now + duration;
    return duration;
}

void mute_cooldown_cancel(mute_cooldown *cooldown) { cooldown->until = 0; }

/* ---- the word being typed ---- */

void mute_composition_clear(mute_composition *composition)
{
    composition->text.length = 0;
    composition->cursor = 0;
}

void mute_composition_free(mute_composition *composition)
{
    mute_text_free(&composition->text);
    composition->cursor = 0;
}

bool mute_composition_insert(mute_composition *composition, const mute_char *text, size_t length)
{
    mute_text *current = &composition->text;
    if (current->length + length > MUTE_MAX_COMPOSITION)
        return false;
    if (!length)
        return true;
    mute_text_reserve(current, current->length + length);
    memmove(current->data + composition->cursor + length, current->data + composition->cursor,
            (current->length - composition->cursor) * sizeof(mute_char));
    memcpy(current->data + composition->cursor, text, length * sizeof(mute_char));
    current->length += length;
    composition->cursor += length;
    return true;
}

void mute_composition_backspace(mute_composition *composition)
{
    mute_text *current = &composition->text;
    if (!composition->cursor)
        return;
    memmove(current->data + composition->cursor - 1, current->data + composition->cursor,
            (current->length - composition->cursor) * sizeof(mute_char));
    current->length--;
    composition->cursor--;
}

void mute_composition_delete(mute_composition *composition)
{
    mute_text *current = &composition->text;
    if (composition->cursor >= current->length)
        return;
    memmove(current->data + composition->cursor, current->data + composition->cursor + 1,
            (current->length - composition->cursor - 1) * sizeof(mute_char));
    current->length--;
}
