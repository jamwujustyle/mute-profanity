/* Checks of the Windows key-handling policy. It uses no Windows interface, so
   these run wherever the core does. No file is read or written, except one
   word list in a fresh temporary folder that is removed again. */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "../../src/core/files.h"
#include "../../src/windows/controller.h"

static int checks, failures;

#define CHECK(condition) \
    do { \
        checks++; \
        if (!(condition)) { \
            failures++; \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        } \
    } while (0)

#define CHECK_TEXT(text, condition) \
    do { \
        checks++; \
        if (!(condition)) { \
            failures++; \
            fprintf(stderr, "%s:%d: %s for \"%s\"\n", __FILE__, __LINE__, #condition, text); \
        } \
    } while (0)

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

enum { PRIVATE = 1, INJECTED = 2, SHORTCUT = 4, NO_ERASE = 8, EMERGENCY = 16, RELEASE = 32, NO_FOCUS = 64, OTHER_FOCUS = 128 };

static mute_settings settings;
static mute_wordlists *lists;
static mute_matcher *matcher;
static mute_controller controller;
static bool started;
static const mute_focus focus = {true, 1, 2, 3}, elsewhere = {true, 4, 5, 6};

/* A fresh controller with the default settings changed by `json`. */
static void start(const char *json)
{
    if (started) {
        mute_controller_free(&controller);
        mute_matcher_free(matcher);
        mute_settings_free(&settings);
    }
    started = true;
    mute_settings_parse(&settings, json, strlen(json));
    matcher = mute_matcher_new(&settings, lists);
    mute_controller_init(&controller, &settings, matcher);
}

/* New rules for the running controller, as a reload makes them. */
static void change_rules(const char *json, bool explicit_refresh, double wall_time)
{
    mute_matcher_free(matcher);
    mute_settings_free(&settings);
    mute_settings_parse(&settings, json, strlen(json));
    matcher = mute_matcher_new(&settings, lists);
    mute_controller_update(&controller, &settings, matcher, explicit_refresh, wall_time);
}

static mute_decision key_at(const char *text, mute_key_kind kind, unsigned flags, double now)
{
    mute_key_event event = {.key = kind, .focus = focus, .down = !(flags & RELEASE), .can_erase = !(flags & NO_ERASE),
                            .shortcut = flags & SHORTCUT, .injected = flags & INJECTED,
                            .private_field = flags & PRIVATE, .emergency = flags & EMERGENCY};
    if (flags & NO_FOCUS)
        event.focus = (mute_focus){0};
    if (flags & OTHER_FOCUS)
        event.focus = elsewhere;
    mute_text decoded = {0};
    mute_utf8_decode(text, strlen(text), &decoded);
    event.text_length = decoded.length < MUTE_KEY_TEXT_MAX ? decoded.length : MUTE_KEY_TEXT_MAX;
    if (event.text_length)
        memcpy(event.text, decoded.data, event.text_length * sizeof(mute_char));
    mute_text_free(&decoded);
    return mute_controller_key(&controller, &event, now, 100);
}

static mute_decision key(const char *text, mute_key_kind kind, unsigned flags) { return key_at(text, kind, flags, 10); }
static mute_decision letter(const char *text) { return key(text, MUTE_KEY_TEXT, 0); }
static mute_decision boundary(void) { return key("", MUTE_KEY_BOUNDARY, 0); }

/* Type every character of `text`; true when none of them was withheld. */
static bool type_flags(const char *text, unsigned flags)
{
    mute_text decoded = {0};
    mute_utf8_decode(text, strlen(text), &decoded);
    bool passed = true;
    for (size_t index = 0; index < decoded.length; index++) {
        char *one = mute_utf8_string(decoded.data + index, 1);
        if (key(one, MUTE_KEY_TEXT, flags).suppress)
            passed = false;
        free(one);
    }
    mute_text_free(&decoded);
    return passed;
}

static bool type(const char *text) { return type_flags(text, 0); }

static bool tracked(const char *expected)
{
    char *text = mute_utf8_string(controller.text.data, controller.text.length);
    bool same = !strcmp(text, expected);
    free(text);
    return same;
}

static void test_reactions(void)
{
    /* The last key is withheld and only what was forwarded is erased. */
    start("{\"escalate\": false}");
    CHECK(type("fuc"));
    mute_decision decision = letter("k");
    CHECK(decision.suppress && decision.erase == 3 && decision.seconds == 8 && decision.reload && tracked(""));
    CHECK(letter("a").suppress && boundary().suppress);

    /* Without the immediate reaction the whole word goes at its boundary. */
    start("{\"escalate\": false, \"instant_trigger\": false}");
    CHECK(type("блядь"));
    decision = boundary();
    CHECK(decision.suppress && decision.erase == 5 && decision.seconds > 0);

    /* A modifier keeps the word, so that Ctrl+Enter is still checked; a shortcut never erases. */
    static const char *const cases[][2] = {{"{\"escalate\": false, \"instant_trigger\": false}", "fuck"},
                                           {"{\"escalate\": false, \"allow_words\": [\"assembly\"]}", "ass"}};
    for (size_t index = 0; index < COUNT(cases); index++) {
        start(cases[index][0]);
        CHECK(type(cases[index][1]));
        CHECK(!key("", MUTE_KEY_MODIFIER, SHORTCUT).suppress && tracked(cases[index][1]));
        decision = key("", MUTE_KEY_BOUNDARY, SHORTCUT);
        CHECK(decision.suppress && decision.seconds > 0 && decision.erase == 0);
    }

    start("{\"escalate\": false}");
    type("hello");
    CHECK(!key("", MUTE_KEY_BACKSPACE, 0).suppress && tracked("hell"));
    CHECK(!boundary().suppress && tracked(""));
    type("fuuuc");
    CHECK(letter("k").erase == 5);

    /* A match joined to innocent text erases the word alone. */
    start("{\"escalate\": false}");
    CHECK(type("path/to/fuc"));
    decision = letter("k");
    CHECK(decision.suppress && decision.erase == 3);

    start("{\"escalate\": false}");
    CHECK(type("hello,ass"));
    decision = boundary();
    CHECK(decision.suppress && decision.erase == 3 && decision.seconds > 0);
    mute_cooldown_cancel(&controller.cooldown);
    /* Punctuation ends the word too, and is itself never forwarded. */
    CHECK(type("ass"));
    decision = letter(".");
    CHECK(decision.suppress && decision.erase == 3);

    /* A key release is never withheld by the policy, and the cooldown ends. */
    start("{\"escalate\": false}");
    type("fuc");
    letter("k");
    CHECK(!key("k", MUTE_KEY_TEXT, RELEASE).suppress);
    CHECK(letter("a").suppress);
    CHECK(!key_at("a", MUTE_KEY_TEXT, 0, 19).suppress && tracked("a"));
}

static void test_ordinary_words(void)
{
    static const char *const words[] = {
        "assume", "assistant", "cocktail", "arsenal", "cumulative", "dickens", "hernia", "ebitda", "xerox",
        "shiitake", "себя", "себе", "соскучился", "хулиган", "бляшка", "херсон", "педикюр", "высшую", "4551234",
        "3614", "381", "a55", "eb1", "5ht"};
    start("{\"escalate\": false}");
    for (size_t index = 0; index < COUNT(words); index++) {
        CHECK_TEXT(words[index], type(words[index]) && tracked(words[index]));
        CHECK_TEXT(words[index], !boundary().suppress);
    }
    CHECK(controller.cooldown.strikes == 0);

    start("{\"allow_words\": [\"assembly\"]}");
    CHECK(type("assembly") && !boundary().suppress);

    /* A very long run is dropped, not kept: nothing is judged until it ends. */
    start("{}");
    char run[MUTE_MAX_COMPOSITION + 501];
    memset(run, 'a', sizeof(run) - 1);
    run[sizeof(run) - 1] = '\0';
    type(run);
    CHECK(controller.text.length <= MUTE_MAX_COMPOSITION && controller.suspended);
    CHECK(!boundary().suppress && !controller.suspended);
}

static void test_changed_rules(const char *list_directory)
{
    /* A stem that arrives while a word is on screen is noticed by the next Backspace. */
    start("{\"escalate\": false}");
    type("novelx");
    lists = mute_wordlists_new(list_directory);
    CHECK(mute_wordlists_reload(lists) == 0 && mute_wordlists_entry_count(lists) == 1);
    change_rules("{\"escalate\": false}", false, 100);
    mute_decision decision = key("", MUTE_KEY_BACKSPACE, 0);
    CHECK(decision.suppress && decision.erase == 6 && decision.seconds > 0 && tracked(""));
    mute_controller_free(&controller);
    mute_matcher_free(matcher);
    mute_settings_free(&settings);
    started = false;
    mute_wordlists_free(lists);
    lists = NULL;

    /* An exact word waits for its boundary. */
    start("{\"escalate\": false}");
    type("novelx");
    change_rules("{\"escalate\": false, \"extra_words\": [\"novel\"]}", false, 100);
    CHECK(!key("", MUTE_KEY_BACKSPACE, 0).suppress && tracked("novel"));
    decision = boundary();
    CHECK(decision.suppress && decision.erase == 5);
}

static void test_pointer(void)
{
    start("{\"escalate\": false}");
    type("ass");
    mute_decision decision = mute_controller_pointer(&controller, focus, true, 10, 100);
    CHECK(decision.suppress && decision.erase == 3 && decision.seconds > 0 && tracked(""));
    /* Every press is withheld during the cooldown; afterwards a safe word passes. */
    CHECK(mute_controller_pointer(&controller, focus, true, 11, 100).suppress);
    mute_cooldown_cancel(&controller.cooldown);
    type("assume");
    decision = mute_controller_pointer(&controller, focus, true, 30, 100);
    CHECK(!decision.suppress && !decision.erase && !decision.seconds && tracked(""));
    /* A press in another window, or on an unknown control, never erases. */
    type("ass");
    CHECK(mute_controller_pointer(&controller, (mute_focus){true, 7, 8, 9}, true, 40, 100).erase == 0);
    mute_cooldown_cancel(&controller.cooldown);
    type("ass");
    decision = mute_controller_pointer(&controller, focus, false, 50, 100);
    CHECK(decision.suppress && decision.erase == 0);

    static const char *const idle[] = {"{\"enabled\": false}", "{\"paused_until\": 101}"};
    for (size_t index = 0; index < COUNT(idle); index++) {
        start(idle[index]);
        type("ass");
        CHECK(!mute_controller_pointer(&controller, focus, true, 10, 100).suppress);
    }
}

static void test_lost_context(void)
{
    /* Whatever may have moved the caret forfeits the erase, and the reaction with it. */
    static const struct {
        const char *text;
        mute_key_kind kind;
        unsigned flags;
    } moves[] = {{"", MUTE_KEY_NAVIGATION, 0}, {"x", MUTE_KEY_TEXT, SHORTCUT}, {"", MUTE_KEY_DEAD, 0},
                 {"", MUTE_KEY_UNKNOWN, 0}};
    for (size_t index = 0; index < COUNT(moves); index++) {
        start("{\"escalate\": false}");
        type("fuc");
        key(moves[index].text, moves[index].kind, moves[index].flags);
        letter("k");
        CHECK(tracked("k") && controller.cooldown.until == 0);
    }
    start("{\"escalate\": false}");
    type("fuc");
    key("k", MUTE_KEY_TEXT, OTHER_FOCUS);
    CHECK(tracked("k") && controller.cooldown.until == 0);
    start("{\"escalate\": false}");
    type("fuc");
    mute_controller_reset(&controller);   /* as a mouse release does */
    letter("k");
    CHECK(tracked("k") && controller.cooldown.until == 0);

    /* With erasing switched off the word is blocked and left alone. */
    start("{\"escalate\": false, \"erase_blocked\": false}");
    type("fuc");
    mute_decision decision = letter("k");
    CHECK(decision.suppress && decision.erase == 0 && decision.seconds == 8);
    start("{\"escalate\": false, \"erase_blocked\": false, \"instant_trigger\": false}");
    type("ass");
    decision = boundary();
    CHECK(decision.suppress && decision.erase == 0);
    start("{\"escalate\": false, \"erase_blocked\": false}");
    type("ass");
    decision = mute_controller_pointer(&controller, focus, true, 10, 100);
    CHECK(decision.suppress && decision.erase == 0);

    /* An unknown field, or a key whose effect on the field is uncertain, never erases. */
    start("{\"escalate\": false}");
    type("fuc");
    decision = key("k", MUTE_KEY_TEXT, NO_ERASE);
    CHECK(decision.suppress && decision.erase == 0);
    static const char *const uncertain[] = {"e\xCC\x81", "\xF0\x9F\x98\x80", "\xCC\x81", "ab"};
    for (size_t index = 0; index < COUNT(uncertain); index++) {
        start("{}");
        type("fuc");
        key(uncertain[index], MUTE_KEY_TEXT, 0);
        CHECK_TEXT(uncertain[index], tracked(""));
    }
    start("{}");
    type("fuc");
    mute_key_event half = {.key = MUTE_KEY_TEXT, .focus = focus, .down = true, .can_erase = true, .text = {0xD800},
                           .text_length = 1};
    mute_controller_key(&controller, &half, 10, 100);
    CHECK(tracked(""));
    start("{}");
    type_flags("fuc", NO_FOCUS);
    decision = key("k", MUTE_KEY_TEXT, NO_FOCUS);
    CHECK(decision.suppress && decision.erase == 0);
}

static void test_not_judged(void)
{
    /* A password field and text sent by a program are not judged and not kept. */
    start("{\"escalate\": false}");
    static const unsigned skipped[] = {PRIVATE, INJECTED};
    for (size_t index = 0; index < COUNT(skipped); index++) {
        type("fuc");
        mute_decision decision = key("k", MUTE_KEY_TEXT, skipped[index]);
        CHECK(!decision.suppress && !decision.reload && tracked(""));
    }
    static const char *const idle[] = {"{\"enabled\": false}", "{\"paused_until\": 101}"};
    for (size_t index = 0; index < COUNT(idle); index++) {
        start(idle[index]);
        CHECK(type("fuck") && tracked(""));
    }
}

static void test_pause(void)
{
    start("{\"pause_minutes\": 12}");
    mute_decision decision = key("", MUTE_KEY_UNKNOWN, EMERGENCY);
    CHECK(decision.pause && decision.suppress && controller.local_pause_until == 100 + 12 * 60);
    /* Releasing the key does nothing. */
    start("{}");
    CHECK(!key("", MUTE_KEY_UNKNOWN, EMERGENCY | RELEASE).pause && controller.local_pause_until == 0);

    /* The pause ends a cooldown and outlives a reload of settings that never recorded it. */
    start("{\"escalate\": false}");
    type("fuc");
    letter("k");
    CHECK(mute_controller_blocking(&controller, 10, 100));
    decision = key("", MUTE_KEY_UNKNOWN, EMERGENCY);
    CHECK(decision.pause && decision.suppress && !mute_controller_blocking(&controller, 10, 100));
    change_rules("{}", false, 100);
    CHECK(type("fuck") && tracked(""));

    /* Only a settings command resumes it. */
    start("{\"escalate\": false}");
    key("", MUTE_KEY_UNKNOWN, EMERGENCY);
    CHECK(controller.local_pause_until > 100);
    change_rules("{\"escalate\": false}", true, 100);
    CHECK(controller.local_pause_until == 0);
    type("fuc");
    CHECK(letter("k").suppress);

    /* Unless the settings themselves are still paused. */
    start("{}");
    key("", MUTE_KEY_UNKNOWN, EMERGENCY);
    change_rules("{\"paused_until\": 400}", true, 100);
    CHECK(controller.local_pause_until > 100 && !mute_controller_active(&controller, 100));

    /* Switching the filter off or pausing it ends a cooldown that is running. */
    start("{\"escalate\": false}");
    type("fuc");
    letter("k");
    change_rules("{\"enabled\": false}", false, 100);
    CHECK(mute_cooldown_remaining(&controller.cooldown, 10) == 0);
}

int main(void)
{
    /* One word list, in a folder of its own. */
    char directory[300], path[340];
#ifdef _WIN32
    char base[200];
    DWORD size = GetTempPathA(sizeof(base), base);
    if (!size || size >= sizeof(base))
        return 2;
    snprintf(directory, sizeof(directory), "%smute-policy-%lu-%lu", base, (unsigned long)GetCurrentProcessId(),
             (unsigned long)GetTickCount());
    if (_mkdir(directory))
        return 2;
#else
    const char *base = getenv("TMPDIR");
    snprintf(directory, sizeof(directory), "%s/mute-policy-XXXXXX", base && *base ? base : "/tmp");
    if (!mkdtemp(directory))
        return 2;
#endif
    snprintf(path, sizeof(path), "%s/custom.txt", directory);
    FILE *file = fopen(path, "wb");
    if (!file)
        return 2;
    fputs("novel*\n", file);
    fclose(file);

    test_reactions();
    test_ordinary_words();
    test_changed_rules(directory);
    test_pointer();
    test_lost_context();
    test_not_judged();
    test_pause();

    mute_controller_free(&controller);
    mute_matcher_free(matcher);
    mute_settings_free(&settings);
    remove(path);
    rmdir(directory);
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
