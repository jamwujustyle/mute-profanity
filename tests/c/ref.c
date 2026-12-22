/* A line-based window onto the C core, for tools/differential.py.

   Each input line is "operation<TAB>argument..."; text travels as hexadecimal
   UTF-8 so that any character can be sent. One output line answers each input
   line. This program exists for checks only and is never installed. */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/core/config.h"
#include "../../src/core/detector.h"
#include "../../src/core/json.h"
#include "../../src/core/matcher.h"
#include "../../src/core/stats.h"
#include "../../src/core/unicode.h"
#include "../../src/core/wordlists.h"
#include "../../src/core/words.h"
#include "../../src/windows/controller.h"

static int nibble(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Decode hexadecimal UTF-8 into an allocated, terminated byte string. */
static char *unhex(const char *hex, size_t length)
{
    char *bytes = mute_alloc(length / 2 + 1);
    size_t count = 0;
    for (size_t index = 0; index + 1 < length; index += 2)
        bytes[count++] = (char)(nibble(hex[index]) * 16 + nibble(hex[index + 1]));
    bytes[count] = '\0';
    return bytes;
}

static void read_text(const char *hex, mute_text *out)
{
    size_t length = strcspn(hex, "\t\n,");
    char *bytes = unhex(hex, length);
    mute_utf8_decode(bytes, length / 2, out);
    free(bytes);
}

static void print_text(const mute_text *text)
{
    size_t count = mute_utf8_encoded_length(text->data, text->length);
    char *bytes = mute_alloc(count + 1);
    mute_utf8_encode(text->data, text->length, bytes);
    for (size_t index = 0; index < count; index++)
        printf("%02x", (unsigned char)bytes[index]);
    printf(" %zu\n", text->length);
    free(bytes);
}

/* "-" for no focus, or a number that stands for a window, a control and a layout. */
static mute_focus read_focus(const char *text)
{
    mute_focus focus = {0};
    if (*text != '-') {
        focus.known = true;
        focus.window = (uintptr_t)atol(text);
        focus.control = focus.window + 1;
        focus.layout = focus.window + 2;
    }
    return focus;
}

static void print_decision(mute_decision decision, const mute_controller *controller)
{
    printf("%d %d %d %d %d ", decision.suppress, decision.erase, decision.seconds, decision.pause, decision.reload);
    char *bytes = mute_utf8_string(controller->text.data, controller->text.length);
    for (const unsigned char *c = (const unsigned char *)bytes; *c; c++)
        printf("%02x", *c);
    free(bytes);
    printf(" %d%d %.3f %.3f\n", controller->erasable, controller->suspended, controller->local_pause_until,
           controller->cooldown.until);
}

static void print_match(const mute_match *match)
{
    if (match && match->dictionary)
        printf("list/%s/%d\n", match->language, match->stem);
    else if (match)
        printf("%s/%s/%s\n", match->language, match->category, match->rule_id);
    else
        puts("-");
}

static void print_bytes(const char *bytes)
{
    for (const unsigned char *cursor = (const unsigned char *)bytes; *cursor; cursor++)
        printf("%02x", *cursor);
    putchar('\n');
}

static mute_day read_day(const char *text)
{
    char copy[11] = {0};
    memcpy(copy, text, strnlen(text, 10));
    mute_day day = 0;
    mute_day_parse(copy, &day);
    return day;
}

/* Split a comma-separated list of hexadecimal words into allocated strings. */
static char **read_words(const char *field, size_t *count)
{
    char **words = NULL;
    *count = 0;
    while (*field && *field != '\t' && *field != '\n') {
        size_t length = strcspn(field, ",\t\n");
        words = mute_realloc(words, (*count + 1) * sizeof(char *));
        words[(*count)++] = unhex(field, length);
        field += length;
        if (*field == ',')
            field++;
    }
    return words;
}

static void free_words(char **words, size_t count)
{
    for (size_t index = 0; index < count; index++)
        free(words[index]);
    free(words);
}

static const char *field(const char *line, int number)
{
    while (number-- > 0) {
        line = strchr(line, '\t');
        if (!line)
            return "";
        line++;
    }
    return line;
}

static void dump_properties(void)
{
    for (mute_char c = 0; c <= 0x10FFFF; c++)
        printf("%u %d%d%d%d%d%d%d\n", mute_category(c), mute_isalpha(c), mute_isdigit(c), mute_isalnum(c),
               mute_isspace(c), mute_is_word_character(c), mute_is_punctuation_or_symbol(c), mute_is_other(c));
}

static void dump_mappings(void)
{
    mute_text out = {0};
    for (mute_char c = 0; c <= 0x10FFFF; c++) {
        if (c >= 0xD800 && c <= 0xDFFF)
            continue;
        mute_nfkc(&c, 1, &out);
        for (size_t index = 0; index < out.length; index++)
            printf("%s%X", index ? "." : "", out.data[index]);
        putchar(' ');
        mute_casefold(&c, 1, &out);
        for (size_t index = 0; index < out.length; index++)
            printf("%s%X", index ? "." : "", out.data[index]);
        putchar('\n');
    }
    mute_text_free(&out);
}

/* Time per judged keystroke and the memory the core holds once it is ready. */
static int measure(void)
{
    static const char *const samples[] = {
        "a", "as", "ass", "assu", "assum", "assume", "hello", "class", "passport", "455", "361", "document",
        "f", "fu", "fuc", "fuck", "what the fuck", "sh1t", "f.u.c.k", "Ð¿ÑÐ¸Ð²ÐµÑ",
        "ÑÐ¾ÑÐºÑÑÐ¸Ð»ÑÑ", "Ð±Ð»ÑÑÑ",
        "the quick brown fox jumps over the lazy dog", "internationalization"};
    enum { SAMPLES = sizeof(samples) / sizeof(samples[0]), ROUNDS = 20000 };
    mute_settings settings;
    mute_settings_defaults(&settings);
    mute_matcher *matcher = mute_matcher_new(&settings, NULL);
    mute_text texts[SAMPLES];
    memset(texts, 0, sizeof(texts));
    for (int index = 0; index < SAMPLES; index++)
        mute_utf8_decode(samples[index], strlen(samples[index]), &texts[index]);
    unsigned long found = 0;
    double begin = mute_monotonic();
    for (int round = 0; round < ROUNDS; round++)
        for (int index = 0; index < SAMPLES; index++) {
            found += mute_matcher_typing(matcher, texts[index].data, texts[index].length) != NULL;
            found += mute_matcher_detect(matcher, texts[index].data, texts[index].length) != NULL;
        }
    double seconds = mute_monotonic() - begin;
    long resident = 0;
    FILE *status = fopen("/proc/self/status", "r");
    char row[256];
    while (status && fgets(row, sizeof(row), status))
        if (!strncmp(row, "VmRSS:", 6))
            resident = atol(row + 6);
    if (status)
        fclose(status);
    printf("%.2f microseconds per judged keystroke (typing and finished-word checks, %d samples, %lu matches)\n",
           seconds * 1e6 / ((double)ROUNDS * SAMPLES), SAMPLES, found);
    printf("%ld KiB resident for the whole process\n", resident);
    for (int index = 0; index < SAMPLES; index++)
        mute_text_free(&texts[index]);
    mute_matcher_free(matcher);
    mute_settings_free(&settings);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "measure"))
        return measure();
    if (argc > 1 && !strcmp(argv[1], "properties")) {
        dump_properties();
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "mappings")) {
        dump_mappings();
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "rules")) {
        for (size_t index = 0; index < mute_rule_count(); index++)
            printf("%s\t%s\n", mute_rule_name(index), mute_rule_pattern(index));
        return 0;
    }
    mute_detector_options options = {.filter_en = true, .filter_ru = true};
    mute_detector *detector = mute_detector_new(&options);
    mute_settings settings;
    mute_settings_defaults(&settings);
    mute_wordlists *lists = NULL;
    mute_matcher *matcher = mute_matcher_new(&settings, lists);
    mute_cooldown cooldown;
    mute_cooldown_init(&cooldown);
    mute_text text = {0}, out = {0}, scratch = {0};
    mute_controller controller;
    mute_controller_init(&controller, &settings, matcher);
    char *line = NULL;
    size_t capacity = 0;
    while (getline(&line, &capacity, stdin) > 0) {
        const char *argument = field(line, 1);
        if (!strncmp(line, "config\t", 7)) {
            size_t allow_count, extra_count;
            char **allow = read_words(field(line, 2), &allow_count);
            char **extra = read_words(field(line, 3), &extra_count);
            mute_detector_options changed = {
                .filter_en = argument[0] == '1', .filter_ru = argument[1] == '1',
                .filter_abbreviations = argument[2] == '1',
                .allow_words = (const char *const *)allow, .allow_count = allow_count,
                .extra_words = (const char *const *)extra, .extra_count = extra_count,
            };
            mute_detector_free(detector);
            detector = mute_detector_new(&changed);
            free_words(allow, allow_count);
            free_words(extra, extra_count);
            puts("ok");
            continue;
        }
        if (!strncmp(line, "settings\t", 9)) {
            /* Settings from JSON text; answers with what would be saved. */
            size_t size = strcspn(argument, "\t\n");
            char *json = unhex(argument, size);
            mute_settings_free(&settings);
            mute_settings_parse(&settings, json, size / 2);
            free(json);
            mute_matcher_free(matcher);
            matcher = mute_matcher_new(&settings, lists);
            char *formatted = mute_settings_format(&settings);
            print_bytes(formatted);
            free(formatted);
            continue;
        }
        if (!strncmp(line, "lists\t", 6)) {
            size_t size = strcspn(argument, "\t\n");
            char *directory = unhex(argument, size);
            mute_wordlists_free(lists);
            lists = mute_wordlists_new(directory);
            free(directory);
            mute_wordlists_reload(lists);
            mute_matcher_free(matcher);
            matcher = mute_matcher_new(&settings, lists);
            printf("%zu", mute_wordlists_entry_count(lists));
            for (size_t index = 0; index < mute_wordlists_error_count(lists); index++) {
                putchar(' ');
                for (const unsigned char *c = (const unsigned char *)mute_wordlists_error(lists, index); *c; c++)
                    printf("%02x", *c);
            }
            putchar('\n');
            continue;
        }
        if (!strncmp(line, "wordcheck\t", 10) || !strncmp(line, "wordsclean\t", 11)) {
            size_t count;
            char **words = read_words(field(line, 2), &count), **cleaned;
            if (line[4] == 'c') {
                puts(count ? mute_word_issue_code(mute_word_check(words[0], argument[0] == '1'))
                           : mute_word_issue_code(mute_word_check("", argument[0] == '1')));
            } else {
                size_t kept;
                mute_word_issue issue = mute_words_clean((const char *const *)words, count, argument[0] == '1',
                                                         &cleaned, &kept);
                if (issue != MUTE_WORD_OK) {
                    puts(mute_word_issue_code(issue));
                } else {
                    printf("ok");
                    for (size_t index = 0; index < kept; index++) {
                        putchar(' ');
                        for (const unsigned char *c = (const unsigned char *)cleaned[index]; *c; c++)
                            printf("%02x", *c);
                    }
                    putchar('\n');
                    mute_words_free(cleaned, kept);
                }
            }
            free_words(words, count);
            continue;
        }
        if (!strncmp(line, "put\t", 4) || !strncmp(line, "get\t", 4)) {
            /* Write or read the counter file as it is, to plant damaged ones and to compare results. */
            char *path = mute_stats_path(), *data = NULL;
            size_t size = strcspn(argument, "\t\n");
            if (line[0] == 'p') {
                char *content = unhex(argument, size);
                FILE *file = fopen(path, "wb");
                if (file) {
                    fwrite(content, 1, size / 2, file);
                    fclose(file);
                }
                free(content);
                puts(file ? "ok" : "failed");
            } else {
                FILE *file = fopen(path, "rb");
                if (!file) {
                    puts("-");
                } else {
                    data = mute_alloc(1 << 20);
                    size_t got = fread(data, 1, (1 << 20) - 1, file);
                    fclose(file);
                    for (size_t index = 0; index < got; index++)
                        printf("%02x", (unsigned char)data[index]);
                    putchar('\n');
                    free(data);
                }
            }
            free(path);
            continue;
        }
        if (!strncmp(line, "record\t", 7)) {
            puts(mute_stats_record(read_day(argument)) ? "ok" : "failed");
            continue;
        }
        if (!strncmp(line, "start\t", 6)) {
            puts(mute_stats_start(read_day(argument)) ? "ok" : "failed");
            continue;
        }
        if (!strncmp(line, "reset\t", 6)) {
            puts(mute_stats_reset(argument[0] == '1', read_day(field(line, 2))) ? "ok" : "failed");
            continue;
        }
        if (!strncmp(line, "summary\t", 8)) {
            mute_stats_summary summary;
            mute_stats_summary_for(read_day(argument), &summary);
            printf("%ld %ld %ld %ld %ld %s %s\n", summary.total, summary.today, summary.week, summary.clean_days,
                   summary.best_clean_days, summary.last_block[0] ? summary.last_block : "-",
                   summary.since[0] ? summary.since : "-");
            continue;
        }
        if (!strncmp(line, "hit\t", 4)) {
            /* hit <seconds> <escalate> <now>: the length of the penalty that starts. */
            mute_settings penalty;
            mute_settings_defaults(&penalty);
            penalty.cooldown_seconds = atoi(argument);
            penalty.escalate = field(line, 2)[0] == '1';
            double now = atof(field(line, 3));
            int duration = mute_cooldown_hit(&cooldown, &penalty, now);
            printf("%d %.3f\n", duration, mute_cooldown_remaining(&cooldown, now + 1.5));
            continue;
        }
        if (!strncmp(line, "knew\t", 5)) {
            /* A fresh Windows policy with the current settings. */
            mute_controller_free(&controller);
            mute_controller_init(&controller, &settings, matcher);
            puts("ok");
            continue;
        }
        if (!strncmp(line, "kupd\t", 5)) {
            /* kupd <explicit> <wall>: hand it the settings that were just read. */
            mute_controller_update(&controller, &settings, matcher, argument[0] == '1', atof(field(line, 2)));
            puts("ok");
            continue;
        }
        if (!strncmp(line, "key\t", 4)) {
            /* key <text> <kind> <focus> <flags> <now> <wall> */
            read_text(argument, &text);
            int flags = atoi(field(line, 4));
            mute_key_event event = {.key = (mute_key_kind)atoi(field(line, 2)), .focus = read_focus(field(line, 3)),
                                    .down = flags & 1, .shortcut = flags & 2, .injected = flags & 4,
                                    .private_field = flags & 8, .can_erase = flags & 16, .emergency = flags & 32};
            event.text_length = text.length < MUTE_KEY_TEXT_MAX ? text.length : MUTE_KEY_TEXT_MAX;
            if (event.text_length)
                memcpy(event.text, text.data, event.text_length * sizeof(mute_char));
            print_decision(mute_controller_key(&controller, &event, atof(field(line, 5)), atof(field(line, 6))),
                           &controller);
            continue;
        }
        if (!strncmp(line, "ptr\t", 4)) {
            /* ptr <focus> <can_erase> <now> <wall> */
            print_decision(mute_controller_pointer(&controller, read_focus(argument), field(line, 2)[0] == '1',
                                                   atof(field(line, 3)), atof(field(line, 4))),
                           &controller);
            continue;
        }
        if (!strncmp(line, "calm\t", 5)) {
            mute_cooldown_init(&cooldown);
            puts("ok");
            continue;
        }
        read_text(argument, &text);
        if (!strncmp(line, "mdetect\t", 8)) {
            print_match(mute_matcher_detect(matcher, text.data, text.length));
        } else if (!strncmp(line, "mtyping\t", 8)) {
            print_match(mute_matcher_typing(matcher, text.data, text.length));
        } else if (!strncmp(line, "completion\t", 11)) {
            puts(mute_matcher_allows_completion(matcher, text.data, text.length) ? "1" : "0");
        } else if (!strncmp(line, "offending\t", 10)) {
            printf("%zu\n", mute_matcher_offending_length(matcher, text.data, text.length));
        } else if (!strncmp(line, "judge\t", 6)) {
            mute_verdict verdict = mute_judge(matcher, &settings, text.data, text.length);
            printf("%d ", verdict.immediate);
            print_match(verdict.match);
        } else if (!strncmp(line, "akey\t", 5)) {
            mute_allow_key(text.data, text.length, &scratch, &out);
            print_text(&out);
        } else if (!strncmp(line, "ldetect\t", 8)) {
            print_match(lists ? mute_wordlists_detect(lists, text.data, text.length) : NULL);
        } else if (!strncmp(line, "ltyping\t", 8)) {
            print_match(lists ? mute_wordlists_typing(lists, text.data, text.length) : NULL);
        } else if (!strncmp(line, "nfkc\t", 5)) {
            mute_nfkc(text.data, text.length, &out);
            print_text(&out);
        } else if (!strncmp(line, "fold\t", 5)) {
            mute_casefold(text.data, text.length, &out);
            print_text(&out);
        } else if (!strncmp(line, "prepare\t", 8)) {
            mute_prepare(text.data, text.length, &out);
            print_text(&out);
        } else if (!strncmp(line, "detect\t", 7)) {
            print_match(mute_detector_detect(detector, text.data, text.length));
        } else if (!strncmp(line, "typing\t", 7)) {
            print_match(mute_detector_typing(detector, text.data, text.length));
        } else {
            puts("?");
        }
    }
    free(line);
    mute_text_free(&text);
    mute_text_free(&out);
    mute_text_free(&scratch);
    mute_detector_free(detector);
    mute_matcher_free(matcher);
    mute_wordlists_free(lists);
    mute_settings_free(&settings);
    return 0;
}
