/* Random and damaged input for every reader in the core.

   Meant to run under the memory and undefined-behaviour detectors
   (`make check-sanitize`): the only wrong outcome is a crash or a report from
   them. Input is generated from a fixed seed, so a failure can be repeated.
   Usage: fuzz [rounds] [seed]. Files are written only inside a temporary
   folder of its own. */
#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../../src/core/config.h"
#include "../../src/core/detector.h"
#include "../../src/core/files.h"
#include "../../src/core/json.h"
#include "../../src/core/matcher.h"
#include "../../src/core/rx.h"
#include "../../src/core/unicode.h"
#include "../../src/core/wordlists.h"
#include "../../src/core/words.h"

static uint64_t state;

static uint32_t next(void)
{
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return (uint32_t)(state >> 16);
}

static uint32_t below(uint32_t limit) { return next() % limit; }

static const char *const seeds[] = {
    "{\"enabled\": true, \"cooldown_seconds\": 8, \"allow_words\": [\"scunthorpe\", \"\\u0431\\u043b\\u0438\\u043d\"], "
    "\"extra_words\": [\"darn*\"], \"paused_until\": 1766380000.25, \"ui_language\": \"ru\"}",
    "{\"days\": {\"2026-05-04\": 3, \"2026-05-09\": 1}, \"total\": 4, \"started\": \"2026-05-01\", \"best_clean_days\": 5}",
    "[1, -2.5e-3, 1e999, NaN, -Infinity, true, false, null, \"\\ud83d\\ude42\\u0000\\n\", {\"a\": {\"a\": []}}]",
    "what the f.u.c.k is th1s $h!t \xD0\xB1\xD0\xBB\xD1\x8F\xD1\x82\xD1\x8C n\xD0\xB0\xD1\x85\xD1\x83\xD0\xB9 455 361 a$$ @$$hole",
    "# list\nMierda\n\"joder\"\ncabr\xC3\xB3n*\r\ntwo words\nab*\n\xEF\xBB\xBFx\xE2\x80\x8By\n\xE2\x80\xA8z\n",
    "(?:f+[\\W_]*)+(?:u|v|\\*){1,3}[ck]{2,}(?:ing|er)?\\Z",
    "e\xCC\x81\xCC\xA7\xE1\xBE\xB0\xCD\x85\xED\x95\x9C\xEF\xAC\x81\xEF\xBC\xA1\xC7\x85\xF0\x9D\x90\x80\xE2\x91\xA0",
};

/* A seed with a few random edits, or plain random bytes. */
static size_t make_input(char *out, size_t capacity)
{
    size_t length;
    if (below(5) == 0) {
        length = below(200);
        for (size_t index = 0; index < length; index++)
            out[index] = (char)below(256);
    } else {
        const char *seed = seeds[below(sizeof(seeds) / sizeof(seeds[0]))];
        length = strlen(seed);
        memcpy(out, seed, length);
        for (uint32_t edits = below(6); edits; edits--) {
            uint32_t kind = below(5);
            size_t at = length ? below((uint32_t)length) : 0;
            if (kind == 0 && length) {
                out[at] = (char)below(256);
            } else if (kind == 1 && length) {
                size_t cut = 1 + below(8);
                if (at + cut > length)
                    cut = length - at;
                memmove(out + at, out + at + cut, length - at - cut);
                length -= cut;
            } else if (kind == 2 && length && length * 2 < capacity) {
                size_t copy = 1 + below((uint32_t)(length - at));
                memmove(out + at + copy, out + at, length - at);
                length += copy;
            } else if (kind == 3 && length + 8 < capacity) {
                static const char *const pieces[] = {"\"", "\\u", "{", "[", "*", "\n", "\xD0", "\xEF\xBB\xBF", "\\", "9999999999"};
                const char *piece = pieces[below(sizeof(pieces) / sizeof(pieces[0]))];
                size_t size = strlen(piece);
                memmove(out + at + size, out + at, length - at);
                memcpy(out + at, piece, size);
                length += size;
            } else if (length) {
                length = at;
            }
        }
    }
    out[length] = '\0';
    return length;
}

int main(int argc, char **argv)
{
    long rounds = argc > 1 ? atol(argv[1]) : 20000;
    state = argc > 2 ? strtoull(argv[2], NULL, 10) : 20261222;
    if (!state)
        state = 1;

    char root[256];
    const char *base = getenv("TMPDIR");
    snprintf(root, sizeof(root), "%s/mute-fuzz-XXXXXX", base && *base ? base : "/tmp");
    if (!mkdtemp(root)) {
        perror("mkdtemp");
        return 2;
    }
    setenv("XDG_CONFIG_HOME", root, 1);
    setenv("HOME", root, 1);
    char *lists_directory = mute_path_join(root, "lists"), *list_path = mute_path_join(lists_directory, "fuzz.txt");
    mute_directory_create(lists_directory);

    mute_detector_options options = {.filter_en = true, .filter_ru = true, .filter_abbreviations = true};
    mute_detector *detector = mute_detector_new(&options);
    mute_wordlists *lists = mute_wordlists_new(lists_directory);
    mute_text text = {0}, out = {0}, scratch = {0};
    static char input[4096];
    unsigned long found = 0;

    for (long round = 0; round < rounds; round++) {
        size_t length = make_input(input, sizeof(input) / 2);

        mute_json *json = mute_json_parse(input, length);
        mute_json_free(json);

        mute_settings settings;
        mute_settings_parse(&settings, input, length);
        char *formatted = mute_settings_format(&settings);
        mute_settings reread;
        mute_settings_parse(&reread, formatted, strlen(formatted));
        char *again = mute_settings_format(&reread);
        if (strcmp(formatted, again)) {
            fprintf(stderr, "round %ld: settings do not survive a second reading\n", round);
            return 1;
        }
        free(again);
        mute_settings_free(&reread);
        free(formatted);

        mute_rx *rx = mute_rx_compile(input);
        mute_word_check(input, round & 1);

        if (mute_utf8_valid(input, length)) {
            mute_utf8_decode(input, length, &text);
            mute_nfkc(text.data, text.length, &out);
            mute_casefold(text.data, text.length, &out);
            mute_prepare(text.data, text.length, &out);
            mute_allow_key(text.data, text.length, &scratch, &out);
            found += mute_detector_detect(detector, text.data, text.length) != NULL;
            found += mute_detector_typing(detector, text.data, text.length) != NULL;
            if (rx)
                mute_rx_fullmatch(rx, text.data, text.length);
            mute_matcher *matcher = mute_matcher_new(&settings, lists);
            found += mute_matcher_detect(matcher, text.data, text.length) != NULL;
            found += mute_matcher_typing(matcher, text.data, text.length) != NULL;
            mute_matcher_offending_length(matcher, text.data, text.length);
            mute_matcher_free(matcher);
            char *round_trip = mute_utf8_string(text.data, text.length);
            if (strlen(round_trip) != strlen(input) || memcmp(round_trip, input, strlen(input))) {
                fprintf(stderr, "round %ld: UTF-8 does not survive decoding and encoding\n", round);
                return 1;
            }
            free(round_trip);
        }
        mute_rx_free(rx);
        mute_settings_free(&settings);

        if (round % 16 == 0) {
            FILE *file = fopen(list_path, "wb");
            if (file) {
                fwrite(input, 1, length, file);
                fclose(file);
            }
            mute_wordlists_reload(lists);
            mute_wordlists_detect(lists, text.data, text.length);
            mute_wordlists_typing(lists, text.data, text.length);
        }
    }

    unlink(list_path);
    rmdir(lists_directory);
    rmdir(root);
    free(list_path);
    free(lists_directory);
    mute_wordlists_free(lists);
    mute_detector_free(detector);
    mute_text_free(&text);
    mute_text_free(&out);
    mute_text_free(&scratch);
    printf("%ld rounds of damaged input, %lu matches, no faults\n", rounds, found);
    return 0;
}
