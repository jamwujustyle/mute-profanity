/* Checks of the C core that need nothing but a C compiler.

   Every file it touches lives in a fresh temporary folder: the settings
   folder is redirected there before anything is read or written, and the
   program stops if that redirection did not take. */
#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "../../src/core/config.h"
#include "../../src/core/detector.h"
#include "../../src/core/files.h"
#include "../../src/core/json.h"
#include "../../src/core/matcher.h"
#include "../../src/core/rx.h"
#include "../../src/core/stats.h"
#include "../../src/core/texts.h"
#include "../../src/core/unicode.h"
#include "../../src/core/wordlists.h"
#include "../../src/core/words.h"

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

static char scratch_root[256];

#ifdef _WIN32
/* The few POSIX calls these checks use, for Windows. */
static int setenv(const char *name, const char *value, int overwrite)
{
    (void)overwrite;
    return _putenv_s(name, value);
}

static int unsetenv(const char *name) { return _putenv_s(name, ""); }

/* Windows lets only some accounts create links; the checks that need one are skipped for the others. */
static bool make_link(const char *target, const char *link)
{
    wchar_t *wide_target = mute_wide(target), *wide_link = mute_wide(link);
    bool made = CreateSymbolicLinkW(wide_link, wide_target, 0x2 /* allowed without elevation in developer mode */) != 0
                || CreateSymbolicLinkW(wide_link, wide_target, 0) != 0;
    /* Believe only a link that is there: an emulated Windows can report success and create nothing. */
    DWORD attributes = GetFileAttributesW(wide_link);
    made = made && attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
    free(wide_target);
    free(wide_link);
    return made;
}
#else
static bool make_link(const char *target, const char *link) { return symlink(target, link) == 0; }
#endif

static int skipped_links;

static mute_text decoded;

static const mute_char *chars(const char *text, size_t *length)
{
    mute_utf8_decode(text, strlen(text), &decoded);
    *length = decoded.length;
    return decoded.data;
}

static const mute_match *detect(mute_detector *detector, const char *text)
{
    size_t length;
    const mute_char *data = chars(text, &length);
    return mute_detector_detect(detector, data, length);
}

static const mute_match *typing(mute_detector *detector, const char *text)
{
    size_t length;
    const mute_char *data = chars(text, &length);
    return mute_detector_typing(detector, data, length);
}

static void write_file(const char *directory, const char *name, const char *content)
{
    char *path = mute_path_join(directory, name);
    FILE *file = fopen(path, "wb");
    if (!file) {
        fprintf(stderr, "cannot write %s\n", path);
        exit(2);
    }
    fwrite(content, 1, strlen(content), file);
    fclose(file);
    free(path);
}

/* ---- text ---- */

static void test_unicode(void)
{
    CHECK(mute_isalpha('a') && mute_isalpha(0x44F) && !mute_isalpha('1') && !mute_isalpha('_'));
    CHECK(mute_isdigit('7') && mute_isdigit(0x0663) && !mute_isdigit('x'));
    CHECK(mute_isalnum(0x4E2D) && !mute_isalnum('-') && !mute_isalnum(0x200B));
    CHECK(mute_isspace(' ') && mute_isspace(0x00A0) && mute_isspace(0x2028) && !mute_isspace('a'));
    CHECK(mute_category('A') == MUTE_LU && mute_category(0x0301) == MUTE_MN && mute_category(0x10FFFF) == MUTE_CN);
    CHECK(mute_is_punctuation_or_symbol('$') && mute_is_punctuation_or_symbol('!') && !mute_is_punctuation_or_symbol('a'));

    CHECK(mute_utf8_valid("plain", 5) && mute_utf8_valid("\xD1\x91", 2) && mute_utf8_valid("\xF0\x9F\x99\x82", 4));
    CHECK(!mute_utf8_valid("\xFF", 1) && !mute_utf8_valid("\xC0\x80", 2) && !mute_utf8_valid("\xED\xA0\x80", 3));
    CHECK(!mute_utf8_valid("\xD1", 1) && !mute_utf8_valid("\xF4\x90\x80\x80", 4));

    mute_text in = {0}, out = {0};
    mute_utf8_decode("\xEF\xBD\x86\xEF\xBD\x95\xEF\xBD\x83\xEF\xBD\x8B", 12, &in);   /* full-width "fuck" */
    mute_nfkc(in.data, in.length, &out);
    CHECK(out.length == 4 && out.data[0] == 'f' && out.data[3] == 'k');
    mute_utf8_decode("e\xCC\x81", 3, &in);   /* e + combining acute */
    mute_nfkc(in.data, in.length, &out);
    CHECK(out.length == 1 && out.data[0] == 0xE9);
    mute_utf8_decode("\xED\x95\x9C", 3, &in);   /* a Hangul syllable survives the round trip */
    mute_nfkc(in.data, in.length, &out);
    CHECK(out.length == 1 && out.data[0] == 0xD55C);
    mute_utf8_decode("STRA\xC3\x9F" "E", 7, &in);
    mute_casefold(in.data, in.length, &out);
    char *folded = mute_utf8_string(out.data, out.length);
    CHECK(!strcmp(folded, "strasse"));
    free(folded);
    mute_text_free(&in);
    mute_text_free(&out);
}

static bool rx_matches(const char *pattern, const char *text)
{
    mute_rx *rx = mute_rx_compile(pattern);
    if (!rx)
        return false;
    size_t length;
    const mute_char *data = chars(text, &length);
    bool matched = mute_rx_fullmatch(rx, data, length);
    mute_rx_free(rx);
    return matched;
}

static void test_patterns(void)
{
    CHECK(rx_matches("a(?:b|cd)*e?\\Z", "abcdcdb") && rx_matches("a(?:b|cd)*e?\\Z", "ae"));
    CHECK(!rx_matches("a(?:b|cd)*e?\\Z", "abcde!") && !rx_matches("a(?:b|cd)*e?", "abc"));
    CHECK(rx_matches("[a-c]{2,3}", "abc") && !rx_matches("[a-c]{2,3}", "a") && !rx_matches("[a-c]{2,3}", "abca"));
    CHECK(rx_matches("x{2}", "xx") && !rx_matches("x{2}", "xxx") && rx_matches("x{2,}", "xxxxx"));
    CHECK(rx_matches("\xD1\x85[\xD1\x83\xD1\x8E]+", "\xD1\x85\xD1\x83\xD1\x8E"));
    CHECK(rx_matches("(?:a*)*b", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab"));
    /* The classic exponential case for backtracking engines finishes at once here. */
    CHECK(!rx_matches("(?:a*)*b", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaac"));
    CHECK(!mute_rx_compile("(") && !mute_rx_compile("[a") && !mute_rx_compile("a{3") && !mute_rx_compile("*a"));
    for (size_t index = 0; index < mute_rule_count(); index++) {
        mute_rx *rx = mute_rx_compile(mute_rule_pattern(index));
        CHECK_TEXT(mute_rule_name(index), rx != NULL);
        mute_rx_free(rx);
    }
}

/* ---- the rules ---- */

static void test_detection(void)
{
    mute_detector_options options = {.filter_en = true, .filter_ru = true};
    mute_detector *detector = mute_detector_new(&options);

    static const char *const english[] = {
        "fuck", "FUCKING", "motherfucker", "clusterfuck", "fuk", "fck", "shit", "bullshit", "bitch", "cunt",
        "ass", "asshole", "dumbass", "dickhead", "cocksucker", "pussy", "bastard", "wanker", "twat", "whore",
        "fuuuuck", "f.u.c.k", "f_u_c_k", "f u c k", "f*ck", "f**k", "$hit", "sh!t", "sh1t", "b1tch", "@sshole",
        "a$$", "@$$hole", "(fuck!)", "oh shit.", "what the fuck"};
    for (size_t index = 0; index < COUNT(english); index++) {
        const mute_match *match = detect(detector, english[index]);
        CHECK_TEXT(english[index], match && !strcmp(match->language, "en"));
    }
    static const char *const russian[] = {
        "хуй", "хуя", "нахуй", "похуй", "охуеть", "пизда", "пиздец", "ебать", "заебал", "долбоёб", "бля", "блять",
        "блядь", "сука", "сучка", "мудак", "говно", "жопа", "срать", "шлюха", "дрочить", "ублюдок", "ссать", "пидр",
        "huy", "nahui", "pizda", "pizdec", "blyat", "suka", "zaebal", "mudak"};
    for (size_t index = 0; index < COUNT(russian); index++) {
        const mute_match *match = detect(detector, russian[index]);
        CHECK_TEXT(russian[index], match && !strcmp(match->language, "ru"));
    }
    /* The two reported bugs: numbers and ordinary words must pass. */
    static const char *const innocent[] = {
        "455", "361", "381", "3614", "4551234", "0361", "5361", "2024", "8 800 555 35 35", "+7 (455) 361-45-55",
        "$5", "5$", "100$", "US$", "wow!", "me@home", "$$$", "@",
        "assume", "class", "pass", "assistant", "bass", "passport", "assess", "classic", "cocktail", "peacock",
        "dickens", "cucumber", "document", "scunthorpe", "shiitake", "analysis", "therapist", "button", "title",
        "соскучился", "ассортимент", "высшую", "Шуйский", "нашу", "находка", "похож", "подстраховать", "хлебать",
        "оскорблять", "употреблять", "рубль", "корабля", "сабля", "мебель", "команда", "страхую",
        "hello world", "the quick brown fox", "привет, как дела?", ""};
    for (size_t index = 0; index < COUNT(innocent); index++)
        CHECK_TEXT(innocent[index], detect(detector, innocent[index]) == NULL);

    /* While a word is still being typed, only a settled match is reported. */
    CHECK(typing(detector, "ass") == NULL && typing(detector, "assum") == NULL);
    CHECK(typing(detector, "asshole") != NULL && typing(detector, "fuck") != NULL);
    CHECK(typing(detector, "45") == NULL && typing(detector, "455") == NULL);
    CHECK(typing(detector, "сук") == NULL);
    CHECK(detect(detector, "wtf") == NULL && detect(detector, "хз") == NULL);
    mute_detector_free(detector);

    /* Languages and abbreviations are separate switches. */
    mute_detector_options english_only = {.filter_en = true}, russian_only = {.filter_ru = true};
    mute_detector_options abbreviations = {.filter_en = true, .filter_ru = true, .filter_abbreviations = true};
    detector = mute_detector_new(&english_only);
    CHECK(detect(detector, "fuck") && !detect(detector, "блять"));
    mute_detector_free(detector);
    detector = mute_detector_new(&russian_only);
    CHECK(!detect(detector, "fuck") && detect(detector, "блять"));
    mute_detector_free(detector);
    detector = mute_detector_new(&abbreviations);
    CHECK(detect(detector, "wtf") && detect(detector, "хз") && !detect(detector, "wtframe"));
    mute_detector_free(detector);

    /* Personal words: exceptions, whole words and stems. */
    static const char *const allow[] = {"shit"}, *const extra[] = {"darn*", "heck", "блин"};
    mute_detector_options personal = {.filter_en = true, .filter_ru = true, .allow_words = allow, .allow_count = 1,
                                      .extra_words = extra, .extra_count = 3};
    detector = mute_detector_new(&personal);
    CHECK(!detect(detector, "shit") && detect(detector, "bullshit"));
    CHECK(detect(detector, "darn") && detect(detector, "DARNED") && detect(detector, "d4rned") && detect(detector, "oh darnit."));
    CHECK(!detect(detector, "dar") && !detect(detector, "darling") && !detect(detector, "undarned"));
    CHECK(detect(detector, "heck") && !detect(detector, "hecker") && detect(detector, "блин") && !detect(detector, "бли"));
    const mute_match *custom = detect(detector, "heck");
    CHECK(custom && !strcmp(custom->category, "custom"));
    mute_detector_free(detector);

    size_t start, length;
    const mute_char *stem = chars(" Darn* ", &length);
    CHECK(mute_stem_of(stem, length, &start) == 4 && start == 1);
    stem = chars("da*", &length);
    CHECK(mute_stem_of(stem, length, &start) == 0);
    stem = chars("darn", &length);
    CHECK(mute_stem_of(stem, length, &start) == 0);
}

static void test_long_input(void)
{
    mute_detector_options options = {.filter_en = true, .filter_ru = true};
    mute_detector *detector = mute_detector_new(&options);
    size_t size = 200000;
    mute_char *text = mute_alloc(size * sizeof(mute_char));
    for (size_t index = 0; index < size; index++)
        text[index] = "a$ ."[index % 4];
    CHECK(mute_detector_detect(detector, text, size) == NULL);
    for (size_t index = 0; index < size; index++)
        text[index] = 'a';
    CHECK(mute_detector_detect(detector, text, size) == NULL);
    CHECK(mute_detector_typing(detector, text, size) == NULL);
    /* Only the end of very long text is examined, and a word at the end is still found. */
    memcpy(text + size - 5, (mute_char[]){' ', 'f', 'u', 'c', 'k'}, 5 * sizeof(mute_char));
    CHECK(mute_detector_detect(detector, text, size) != NULL);
    free(text);
    mute_detector_free(detector);
}

/* ---- the typing session ---- */

static const mute_match *matcher_detect(mute_matcher *matcher, const char *text)
{
    size_t length;
    const mute_char *data = chars(text, &length);
    return mute_matcher_detect(matcher, data, length);
}

static void test_matcher(void)
{
    mute_settings settings;
    mute_settings_defaults(&settings);
    static const char *const allow[] = {"Scunthorpe!", "assassin", "shitake"};
    mute_settings_set_words(&settings.allow_words, &settings.allow_count, allow, 3);
    mute_matcher *matcher = mute_matcher_new(&settings, NULL);
    size_t length;
    const mute_char *data;

    CHECK(matcher_detect(matcher, "fuck") && !matcher_detect(matcher, "shitake") && !matcher_detect(matcher, "\"Shitake\""));
    data = chars("shita", &length);
    CHECK(mute_matcher_allows_completion(matcher, data, length) && !mute_matcher_typing(matcher, data, length));
    data = chars("shitb", &length);
    CHECK(!mute_matcher_allows_completion(matcher, data, length));
    data = chars("", &length);
    CHECK(!mute_matcher_allows_completion(matcher, data, length));

    /* Only the offending tail of a run is erased. */
    data = chars("hello fuck", &length);
    CHECK(mute_matcher_offending_length(matcher, data, length) == 4);
    data = chars("fuck", &length);
    CHECK(mute_matcher_offending_length(matcher, data, length) == 4);
    data = chars("f u c k", &length);
    CHECK(mute_matcher_offending_length(matcher, data, length) == 7);

    data = chars("asshole", &length);
    mute_verdict verdict = mute_judge(matcher, &settings, data, length);
    CHECK(verdict.match && verdict.immediate);
    data = chars("ass", &length);
    verdict = mute_judge(matcher, &settings, data, length);
    CHECK(verdict.match && !verdict.immediate);
    settings.instant_trigger = false;
    data = chars("asshole", &length);
    verdict = mute_judge(matcher, &settings, data, length);
    CHECK(verdict.match && !verdict.immediate);
    data = chars("assume", &length);
    verdict = mute_judge(matcher, &settings, data, length);
    CHECK(!verdict.match && !verdict.immediate);
    mute_matcher_free(matcher);
    mute_settings_free(&settings);

    mute_text scratch = {0}, key = {0};
    data = chars("\xC2\xAB\xD0\x81\xD0\x9B\xD0\x9A\xD0\x90!\xC2\xBB", &length);   /* «ЁЛКА!» */
    mute_allow_key(data, length, &scratch, &key);
    char *text = mute_utf8_string(key.data, key.length);
    CHECK(!strcmp(text, "ёлка"));
    free(text);
    mute_text_free(&scratch);
    mute_text_free(&key);
}

static void test_cooldown_and_composition(void)
{
    mute_settings settings;
    mute_settings_defaults(&settings);
    mute_cooldown cooldown;
    mute_cooldown_init(&cooldown);
    CHECK(mute_cooldown_remaining(&cooldown, 100) == 0);
    CHECK(mute_cooldown_hit(&cooldown, &settings, 100) == 8);
    CHECK(fabs(mute_cooldown_remaining(&cooldown, 103) - 5) < 1e-9);
    CHECK(mute_cooldown_hit(&cooldown, &settings, 120) == 16);
    CHECK(mute_cooldown_hit(&cooldown, &settings, 140) == 32);
    CHECK(mute_cooldown_hit(&cooldown, &settings, 160) == 60);   /* 64 is capped */
    CHECK(mute_cooldown_hit(&cooldown, &settings, 500) == 8);    /* five calm minutes reset it */
    settings.escalate = false;
    CHECK(mute_cooldown_hit(&cooldown, &settings, 510) == 8);
    mute_cooldown_cancel(&cooldown);
    CHECK(mute_cooldown_remaining(&cooldown, 511) == 0);
    CHECK(mute_monotonic() > 0 && mute_wall_clock() > 1700000000.0);
    mute_settings_free(&settings);

    mute_composition composition = {0};
    size_t length;
    const mute_char *data = chars("helo", &length);
    CHECK(mute_composition_insert(&composition, data, length) && composition.cursor == 4);
    composition.cursor = 3;
    data = chars("l", &length);
    CHECK(mute_composition_insert(&composition, data, length));
    char *text = mute_utf8_string(composition.text.data, composition.text.length);
    CHECK(!strcmp(text, "hello") && composition.cursor == 4);
    free(text);
    mute_composition_backspace(&composition);
    mute_composition_delete(&composition);
    text = mute_utf8_string(composition.text.data, composition.text.length);
    CHECK(!strcmp(text, "hel") && composition.cursor == 3);
    free(text);
    mute_composition_delete(&composition);
    composition.cursor = 0;
    mute_composition_backspace(&composition);
    CHECK(composition.text.length == 3);
    mute_char filler[MUTE_MAX_COMPOSITION];
    for (size_t index = 0; index < COUNT(filler); index++)
        filler[index] = 'x';
    CHECK(!mute_composition_insert(&composition, filler, MUTE_MAX_COMPOSITION) && composition.text.length == 3);
    CHECK(mute_composition_insert(&composition, filler, MUTE_MAX_COMPOSITION - 3));
    CHECK(composition.text.length == MUTE_MAX_COMPOSITION && !mute_composition_insert(&composition, filler, 1));
    mute_composition_clear(&composition);
    CHECK(composition.text.length == 0 && composition.cursor == 0);
    mute_composition_free(&composition);
}

/* ---- files ---- */

static void test_json(void)
{
    static const char text[] = "{\"a\": [1, 2.5, -3e2, true, null, \"x\\u00e9\\ud83d\\ude42\\n\"], \"a\": {\"b\": 7}, \"n\": NaN}";
    mute_json *root = mute_json_parse(text, strlen(text));
    CHECK(root && root->type == MUTE_JSON_OBJECT);
    const mute_json *a = root ? mute_json_get(root, "a") : NULL;
    CHECK(a && a->type == MUTE_JSON_OBJECT && mute_json_get(a, "b")->whole == 7);   /* the last duplicate wins */
    CHECK(root && isnan(mute_json_get(root, "n")->number) && !mute_json_get(root, "missing"));
    mute_json_free(root);

    static const char list[] = "[1, 2.5, -3e2, true, null, \"x\\u00e9\\ud83d\\ude42\\n\", 123456789012345678901234567890]";
    root = mute_json_parse(list, strlen(list));
    CHECK(root && root->type == MUTE_JSON_ARRAY && root->count == 7);
    if (root && root->count == 7) {
        CHECK(root->items[0]->integer && root->items[0]->whole == 1);
        CHECK(!root->items[1]->integer && root->items[1]->number == 2.5 && root->items[2]->number == -300);
        CHECK(root->items[3]->type == MUTE_JSON_BOOL && root->items[3]->boolean && root->items[4]->type == MUTE_JSON_NULL);
        CHECK(!strcmp(root->items[5]->string, "x\xC3\xA9\xF0\x9F\x99\x82\n"));
        CHECK(root->items[6]->integer && root->items[6]->number > 1e29);
    }
    mute_json_free(root);

    static const char *const broken[] = {"", "{", "[1,]", "{\"a\":1,}", "{'a': 1}", "01", "1.", ".5", "+1", "[1] x",
                                         "\"unterminated", "\"bad\\q\"", "nul", "{\"a\" 1}", "\"tab\there\"", "\xFF"};
    for (size_t index = 0; index < COUNT(broken); index++)
        CHECK_TEXT(broken[index], mute_json_parse(broken[index], strlen(broken[index])) == NULL);
    char deep[400];
    memset(deep, '[', 200);
    memset(deep + 200, ']', 200);
    CHECK(mute_json_parse(deep, 400) == NULL);

    mute_buffer buffer = {0};
    mute_buffer_json_string(&buffer, "q\"\\\n\t\x01 ё");
    mute_buffer_text(&buffer, " ");
    mute_buffer_json_double(&buffer, 0.1);
    mute_buffer_text(&buffer, " ");
    mute_buffer_json_double(&buffer, 1766380000.25);
    mute_buffer_text(&buffer, " ");
    mute_buffer_json_double(&buffer, 3);
    mute_buffer_append(&buffer, "", 1);
    CHECK(!strcmp(buffer.data, "\"q\\\"\\\\\\n\\t\\u0001 ё\" 0.1 1766380000.25 3.0"));
    mute_buffer_free(&buffer);
}

static void test_settings(void)
{
    mute_settings settings, loaded;
    mute_settings_defaults(&settings);
    CHECK(settings.enabled && settings.cooldown_seconds == 8 && settings.escalate && settings.filter_en
          && settings.filter_ru && settings.beep && settings.instant_trigger && !settings.filter_abbreviations
          && settings.erase_blocked && settings.track_stats && settings.pause_minutes == 5
          && !strcmp(settings.ui_language, "auto") && settings.paused_until == 0);

    /* Nothing has been saved yet: loading gives the defaults. */
    mute_settings_load(&loaded);
    CHECK(loaded.enabled && loaded.cooldown_seconds == 8 && loaded.allow_count == 0);
    mute_settings_free(&loaded);

    static const char *const allow[] = {"scunthorpe"}, *const extra[] = {"darn*", "блин"};
    mute_settings_set_words(&settings.allow_words, &settings.allow_count, allow, 1);
    mute_settings_set_words(&settings.extra_words, &settings.extra_count, extra, 2);
    settings.cooldown_seconds = 12;
    settings.beep = false;
    settings.paused_until = 1766380000.25;
    strcpy(settings.ui_language, "ru");
    CHECK(mute_settings_save(&settings));
    mute_settings_load(&loaded);
    CHECK(loaded.cooldown_seconds == 12 && !loaded.beep && loaded.paused_until == 1766380000.25
          && !strcmp(loaded.ui_language, "ru") && loaded.allow_count == 1 && loaded.extra_count == 2
          && !strcmp(loaded.extra_words[1], "блин") && !strcmp(loaded.allow_words[0], "scunthorpe"));
    mute_settings_free(&loaded);

    /* The file is private to the user and no temporary file is left behind. */
    char *directory = mute_config_dir(), *path = mute_config_path();
#ifndef _WIN32
    struct stat info;
    CHECK(!stat(path, &info) && (info.st_mode & 0077) == 0);
    CHECK(!stat(directory, &info) && (info.st_mode & 0077) == 0);
#endif
    char **names;
    size_t count;
    CHECK(mute_directory_list(directory, &names, &count) && count == 1 && !strcmp(names[0], "config.json"));
    mute_names_free(names, count);

    /* Out-of-range and wrongly typed values fall back; unknown keys are ignored. */
    static const char odd[] = "{\"cooldown_seconds\": 500, \"pause_minutes\": 0, \"enabled\": \"yes\", \"beep\": false,"
                              " \"ui_language\": \"de\", \"paused_until\": -5, \"allow_words\": [\" Ok \", 3, \"ok\", \"\"],"
                              " \"extra_words\": \"no\", \"surprise\": [1, 2]}";
    mute_settings_parse(&loaded, odd, strlen(odd));
    CHECK(loaded.cooldown_seconds == 60 && loaded.pause_minutes == 1 && loaded.enabled && !loaded.beep
          && !strcmp(loaded.ui_language, "auto") && loaded.paused_until == 0 && loaded.extra_count == 0);
    /* Entries are trimmed and exact repeats dropped; letter case is kept as typed. */
    CHECK(loaded.allow_count == 2 && !strcmp(loaded.allow_words[0], "Ok") && !strcmp(loaded.allow_words[1], "ok"));
    mute_settings_free(&loaded);

    write_file(directory, "config.json", "{ this is not json");
    mute_settings_load(&loaded);
    CHECK(loaded.enabled && loaded.cooldown_seconds == 8 && loaded.allow_count == 0);
    mute_settings_free(&loaded);

    mute_settings copy;
    mute_settings_copy(&copy, &settings);
    CHECK(copy.extra_count == 2 && copy.extra_words != settings.extra_words && !strcmp(copy.extra_words[0], "darn*"));
    mute_settings_free(&copy);
    mute_file_remove(path);
    free(path);
    free(directory);
    mute_settings_free(&settings);
}

static void test_stats(void)
{
    mute_day monday = mute_day_from(2026, 5, 4), parsed;
    char text[11];
    mute_day_format(monday, text);
    CHECK(!strcmp(text, "2026-05-04") && mute_day_parse("2026-05-04", &parsed) && parsed == monday);
    CHECK(mute_day_from(2024, 3, 1) - mute_day_from(2024, 2, 28) == 2);   /* a leap year */
    CHECK(!mute_day_parse("2026-02-30", &parsed) && !mute_day_parse("2026-5-4", &parsed)
          && !mute_day_parse("nonsense", &parsed) && !mute_day_parse("", &parsed));
    CHECK(mute_day_today() > mute_day_from(2025, 1, 1));

    mute_stats_summary summary;
    mute_stats_summary_for(monday, &summary);
    CHECK(summary.total == 0 && summary.today == 0 && !summary.last_block[0] && !summary.since[0]);

    CHECK(mute_stats_start(monday));
    CHECK(mute_stats_record(monday + 2) && mute_stats_record(monday + 2) && mute_stats_record(monday + 3));
    mute_stats_summary_for(monday + 3, &summary);
    CHECK(summary.total == 3 && summary.today == 1 && summary.week == 3 && summary.clean_days == 0);
    CHECK(summary.best_clean_days == 2 && !strcmp(summary.last_block, "2026-05-07") && !strcmp(summary.since, "2026-05-04"));
    mute_stats_summary_for(monday + 13, &summary);
    CHECK(summary.total == 3 && summary.today == 0 && summary.week == 0 && summary.clean_days == 10);

    /* The file holds dates and counts and nothing else. */
    char *path = mute_stats_path(), *data;
    size_t length;
    CHECK(mute_file_read(path, 1 << 20, true, &data, &length) == MUTE_FILE_OK);
    CHECK(!strcmp(data, "{\n  \"best_clean_days\": 2,\n  \"days\": {\n    \"2026-05-06\": 2,\n    \"2026-05-07\": 1\n  },\n"
                        "  \"started\": \"2026-05-04\",\n  \"total\": 3\n}\n"));
    free(data);

    /* Days older than the kept window are dropped; the total is not. */
    CHECK(mute_stats_record(monday + 500));
    CHECK(mute_file_read(path, 1 << 20, true, &data, &length) == MUTE_FILE_OK);
    CHECK(!strstr(data, "2026-05-06") && strstr(data, "\"total\": 4"));
    free(data);

    CHECK(mute_stats_reset(true, monday + 501));
    mute_stats_summary_for(monday + 501, &summary);
    CHECK(summary.total == 0 && !strcmp(summary.since, "2027-09-17"));
    CHECK(mute_stats_reset(false, monday) && !mute_file_exists(path));

    /* A damaged file is an empty history, not an error. */
    char *directory = mute_config_dir();
    write_file(directory, MUTE_STATS_FILE, "[\"not\", \"counters\"");
    mute_stats_summary_for(monday, &summary);
    CHECK(summary.total == 0);
    CHECK(mute_stats_record(monday));
    mute_stats_summary_for(monday, &summary);
    CHECK(summary.total == 1 && summary.today == 1);
    mute_stats_reset(false, monday);
    free(directory);
    free(path);
}

static void test_texts(void)
{
    /* Every text exists in both languages, under a name of its own. */
    for (int key = 0; key < MUTE_T_COUNT; key++) {
        const char *name = mute_text_key_name((mute_text_key)key);
        CHECK_TEXT(name, mute_tr(MUTE_LANGUAGE_EN, key)[0] && mute_tr(MUTE_LANGUAGE_RU, key)[0]);
        CHECK_TEXT(name, mute_text_key_named(name) == (mute_text_key)key);
    }
    CHECK(mute_text_key_named("no_such_text") == MUTE_T_COUNT);
    CHECK(!strcmp(mute_tr(MUTE_LANGUAGE_EN, MUTE_T_SAVED), "Settings saved."));
    CHECK(!strcmp(mute_tr(MUTE_LANGUAGE_RU, MUTE_T_SAVED), "Настройки сохранены."));

    char *text = mute_tr_format(MUTE_LANGUAGE_EN, MUTE_T_PAUSE_BUTTON, "minutes", "12", NULL);
    CHECK_TEXT(text, !strcmp(text, "Pause 12 min"));
    free(text);
    text = mute_tr_format(MUTE_LANGUAGE_RU, MUTE_T_PAUSED, "minutes", "12", NULL);
    CHECK_TEXT(text, !strcmp(text, "Пауза включена на 12 мин."));
    free(text);
    text = mute_tr_format(MUTE_LANGUAGE_EN, MUTE_T_STATS_COUNTS, "total", "3", "today", "1", "week", "2", NULL);
    CHECK_TEXT(text, !strcmp(text, "Today: 1 · Last 7 days: 2 · Total: 3"));
    free(text);
    /* A value is text, never a pattern: braces in it stay as they are. */
    text = mute_tr_format(MUTE_LANGUAGE_EN, MUTE_T_SAVE_FAILED, "error", "{minutes} {error} %s", NULL);
    CHECK_TEXT(text, !strcmp(text, "Could not save: {minutes} {error} %s"));
    free(text);
    /* A place without a value is left visible instead of being dropped. */
    text = mute_tr_format(MUTE_LANGUAGE_EN, MUTE_T_PAUSE_BUTTON, NULL);
    CHECK_TEXT(text, !strcmp(text, "Pause {minutes} min"));
    free(text);

    CHECK(mute_language_resolve("ru") == MUTE_LANGUAGE_RU && mute_language_resolve("en") == MUTE_LANGUAGE_EN);
    static const struct {
        const char *all, *messages, *language, *lang;
        mute_language expected;
    } systems[] = {
        {"ru_RU.UTF-8", NULL, NULL, "en_US.UTF-8", MUTE_LANGUAGE_RU},
        {"en_US.UTF-8", "ru_RU.UTF-8", NULL, "ru_RU.UTF-8", MUTE_LANGUAGE_EN},
        {NULL, "ru_RU.UTF-8", NULL, "en_US.UTF-8", MUTE_LANGUAGE_RU},
        {NULL, NULL, "ru:en", "en_US.UTF-8", MUTE_LANGUAGE_RU},
        {NULL, NULL, NULL, "ru_KZ.UTF-8", MUTE_LANGUAGE_RU},
        {NULL, NULL, NULL, "kk_KZ.UTF-8", MUTE_LANGUAGE_EN},
        {"C", NULL, NULL, "ru_RU.UTF-8", MUTE_LANGUAGE_RU},
        {"POSIX", "C", "", "C.UTF-8", MUTE_LANGUAGE_EN},
        {NULL, NULL, NULL, NULL, MUTE_LANGUAGE_EN},
    };
    static const char *const variables[] = {"LC_ALL", "LC_MESSAGES", "LANGUAGE", "LANG"};
    for (size_t index = 0; index < COUNT(systems); index++) {
        const char *const values[] = {systems[index].all, systems[index].messages, systems[index].language,
                                      systems[index].lang};
        for (size_t variable = 0; variable < COUNT(variables); variable++) {
            if (values[variable])
                setenv(variables[variable], values[variable], 1);
            else
                unsetenv(variables[variable]);
        }
        CHECK_TEXT(systems[index].lang ? systems[index].lang : "(none)", mute_system_language() == systems[index].expected);
        CHECK(mute_language_resolve("auto") == systems[index].expected && mute_language_resolve("") == systems[index].expected);
    }
    for (size_t variable = 0; variable < COUNT(variables); variable++)
        unsetenv(variables[variable]);

    CHECK(mute_tr_word_issue(MUTE_WORD_SPACES) == MUTE_T_WORD_SPACES && mute_tr_word_issue(MUTE_WORD_TOO_MANY) == MUTE_T_WORD_TOO_MANY);
    CHECK(mute_tr_word_issue(MUTE_WORD_ALLOW_STAR) == MUTE_T_WORD_ALLOW_STAR && mute_tr_word_issue(MUTE_WORD_STEM) == MUTE_T_WORD_STEM);
    CHECK(mute_tr_word_issue(MUTE_WORD_TOO_LONG) == MUTE_T_WORD_TOO_LONG && mute_tr_word_issue(MUTE_WORD_NO_LETTERS) == MUTE_T_WORD_NO_LETTERS);

    static const char *const extra[] = {"zorglub"};
    mute_detector_options options = {.filter_en = true, .filter_ru = true, .filter_abbreviations = true,
                                     .extra_words = extra, .extra_count = 1};
    mute_detector *detector = mute_detector_new(&options);
    static const struct {
        const char *word, *english, *russian;
    } rules[] = {{"fuck", "English profanity", "английская брань"},
                 {"\xd0\xb1\xd0\xbb\xd1\x8f\xd0\xb4\xd1\x8c", "Russian profanity", "русская брань"},
                 {"wtf", "English abbreviation", "английское сокращение"},
                 {"zorglub", "your blocked words", "мои запрещённые слова"}};
    for (size_t index = 0; index < COUNT(rules); index++) {
        const mute_match *match = detect(detector, rules[index].word);
        CHECK_TEXT(rules[index].english, match != NULL);
        if (!match)
            continue;
        char *english = mute_tr_rule(MUTE_LANGUAGE_EN, match), *russian = mute_tr_rule(MUTE_LANGUAGE_RU, match);
        CHECK_TEXT(english, !strcmp(english, rules[index].english));
        CHECK_TEXT(russian, !strcmp(russian, rules[index].russian));
        free(english);
        free(russian);
    }
    mute_detector_free(detector);
}

static void test_words(void)
{
    CHECK(mute_word_check("heck", true) == MUTE_WORD_OK && mute_word_check("darn*", true) == MUTE_WORD_OK);
    CHECK(mute_word_check("da*", true) == MUTE_WORD_STEM && mute_word_check("d*rn", true) == MUTE_WORD_STEM);
    CHECK(mute_word_check("darn*", false) == MUTE_WORD_ALLOW_STAR && mute_word_check("two words", true) == MUTE_WORD_SPACES);
    CHECK(mute_word_check("...", true) == MUTE_WORD_NO_LETTERS && mute_word_check("", true) == MUTE_WORD_NO_LETTERS);
    char longest[2 * 129 + 1] = "";
    for (int index = 0; index < 129; index++)
        strcat(longest, "ф");
    CHECK(mute_word_check(longest, true) == MUTE_WORD_TOO_LONG);
    longest[2 * 128] = '\0';
    CHECK(mute_word_check(longest, true) == MUTE_WORD_OK);
    CHECK(!strcmp(mute_word_issue_code(MUTE_WORD_TOO_MANY), "too_many") && !strcmp(mute_word_issue_code(MUTE_WORD_STEM), "stem"));

    static const char *const entries[] = {" Heck ", "heck", "БЛИН", "darn*", "", "HECK"};
    char **cleaned;
    size_t count;
    CHECK(mute_words_clean(entries, COUNT(entries), true, &cleaned, &count) == MUTE_WORD_OK && count == 3);
    CHECK(!strcmp(cleaned[0], "heck") && !strcmp(cleaned[1], "блин") && !strcmp(cleaned[2], "darn*"));
    mute_words_free(cleaned, count);
    CHECK(mute_words_clean(entries, COUNT(entries), false, &cleaned, &count) == MUTE_WORD_ALLOW_STAR);
}

static void test_wordlists(void)
{
    char *directory = mute_wordlist_dir();
    mute_wordlists *lists = mute_wordlists_new(directory);
    CHECK(mute_wordlists_reload(lists) == 1 && !strcmp(mute_wordlists_error(lists, 0), "Cannot read the word-list directory."));
    CHECK(mute_directory_create(directory));
    CHECK(mute_wordlists_reload(lists) == 0 && mute_wordlists_entry_count(lists) == 0);

    write_file(directory, "es.txt", "\xEF\xBB\xBF# Spanish\nMierda\n\"joder\"\ncabr\xC3\xB3n*\n\ntwo words\nab*\n");
    write_file(directory, "de.txt", "schei\xC3\x9F" "e\r\nmierda\r\n");
    write_file(directory, "notes.md", "ignored\n");
    write_file(directory, "bad.txt", "ok\n\xFF\xFE\n");
    char *target = mute_path_join(directory, "notes.md"), *link = mute_path_join(directory, "link.txt");
    bool linked = make_link(target, link);
    free(target);
    free(link);

    CHECK(mute_wordlists_reload(lists) == (linked ? 4 : 3));
    CHECK(!strcmp(mute_wordlists_error(lists, 0), "bad.txt: file is not valid UTF-8."));
    CHECK(!strcmp(mute_wordlists_error(lists, 1), "es.txt:6: use one word per line; phrases are not supported."));
    CHECK(!strcmp(mute_wordlists_error(lists, 2), "es.txt:7: stem must contain at least 3 characters."));
    if (linked)
        CHECK(!strcmp(mute_wordlists_error(lists, 3), "link.txt: symbolic links are skipped."));
    else
        skipped_links++;
    CHECK(mute_wordlists_entry_count(lists) == 4);   /* "mierda" counts once: the first file to list it wins */

    size_t length;
    const mute_char *data = chars("¡MIERDA!", &length);
    const mute_match *match = mute_wordlists_detect(lists, data, length);
    CHECK(match && match->dictionary && !match->stem && !strcmp(match->language, "de") && !strcmp(match->category, "custom"));
    data = chars("los CABRÓNAZOS", &length);
    match = mute_wordlists_detect(lists, data, length);
    CHECK(match && match->stem && !strcmp(match->language, "es"));
    data = chars("SCHEISSE", &length);
    CHECK(mute_wordlists_detect(lists, data, length) != NULL);
    data = chars("joderse", &length);
    CHECK(mute_wordlists_detect(lists, data, length) == NULL);
    data = chars("cabron", &length);   /* accents are kept: this is a different word */
    CHECK(mute_wordlists_detect(lists, data, length) == NULL);
    data = chars("cabrón", &length);
    CHECK(mute_wordlists_typing(lists, data, length) != NULL);
    data = chars("joder", &length);
    CHECK(mute_wordlists_typing(lists, data, length) == NULL && mute_wordlists_detect(lists, data, length) != NULL);

    /* The matcher consults the lists after the built-in rules. */
    mute_settings settings;
    mute_settings_defaults(&settings);
    mute_matcher *matcher = mute_matcher_new(&settings, lists);
    CHECK(matcher_detect(matcher, "joder") && matcher_detect(matcher, "fuck") && !matcher_detect(matcher, "hola"));
    mute_matcher_free(matcher);
    mute_settings_free(&settings);
    mute_wordlists_free(lists);
    free(directory);
}

static void test_files(void)
{
    char *directory = mute_config_dir(), *path = mute_path_join(directory, "sample.json"), *data;
    size_t length;
    CHECK(mute_file_read(path, 100, true, &data, &length) == MUTE_FILE_MISSING);
    CHECK(mute_file_write(path, ".sample-", "abc", 3));
    CHECK(mute_file_read(path, 100, true, &data, &length) == MUTE_FILE_OK && length == 3 && !strcmp(data, "abc"));
    free(data);
    CHECK(mute_file_read(path, 2, true, &data, &length) == MUTE_FILE_TOO_LARGE);
    CHECK(mute_file_read(directory, 100, true, &data, &length) == MUTE_FILE_NOT_REGULAR);
    char *link = mute_path_join(directory, "sample-link.json");
    if (make_link(path, link)) {
        CHECK(mute_file_read(link, 100, false, &data, &length) == MUTE_FILE_SYMLINK);
        CHECK(mute_file_read(link, 100, true, &data, &length) == MUTE_FILE_OK && length == 3);
        free(data);
        CHECK(mute_file_remove(link));
    } else {
        skipped_links++;
    }
    CHECK(mute_file_remove(path) && !mute_file_exists(path) && mute_file_remove(path));
    free(link);
    free(path);
    free(directory);
}

static void isolate(void)
{
#ifdef _WIN32
    char base[160];
    DWORD size = GetTempPathA(sizeof(base), base);
    if (!size || size >= sizeof(base)) {
        fprintf(stderr, "no temporary folder\n");
        exit(2);
    }
    snprintf(scratch_root, sizeof(scratch_root), "%smute-test-%lu-%lu", base, (unsigned long)GetCurrentProcessId(),
             (unsigned long)GetTickCount());
    if (_mkdir(scratch_root)) {
        perror("mkdir");
        exit(2);
    }
#else
    const char *base = getenv("TMPDIR");
    snprintf(scratch_root, sizeof(scratch_root), "%s/mute-test-XXXXXX", base && *base ? base : "/tmp");
    if (!mkdtemp(scratch_root)) {
        perror("mkdtemp");
        exit(2);
    }
#endif
    setenv("XDG_CONFIG_HOME", scratch_root, 1);
    setenv("HOME", scratch_root, 1);
    char *directory = mute_config_dir();
    if (strncmp(directory, scratch_root, strlen(scratch_root))) {
        fprintf(stderr, "the settings folder %s is outside the test folder; stopping\n", directory);
        exit(2);
    }
    free(directory);
}

static void remove_tree(void)
{
    /* Only the names these checks create, inside the folder made above. */
    static const char *const names[] = {
        "mute-profanity/wordlists/es.txt", "mute-profanity/wordlists/de.txt", "mute-profanity/wordlists/notes.md",
        "mute-profanity/wordlists/bad.txt", "mute-profanity/wordlists/link.txt", "mute-profanity/config.json",
        "mute-profanity/stats.json"};
    char path[512];
    for (size_t index = 0; index < COUNT(names); index++) {
        snprintf(path, sizeof(path), "%s/%s", scratch_root, names[index]);
        remove(path);
    }
    snprintf(path, sizeof(path), "%s/mute-profanity/wordlists", scratch_root);
    rmdir(path);
    snprintf(path, sizeof(path), "%s/mute-profanity", scratch_root);
    rmdir(path);
    rmdir(scratch_root);
}

int main(void)
{
    isolate();
    test_unicode();
    test_patterns();
    test_detection();
    test_long_input();
    test_matcher();
    test_cooldown_and_composition();
    test_json();
    test_files();
    test_settings();
    test_stats();
    test_words();
    test_wordlists();
    test_texts();
    remove_tree();
    mute_text_free(&decoded);
#ifndef _WIN32
    CHECK(skipped_links == 0);
#endif
    if (skipped_links)
        printf("%d group(s) of symbolic-link checks skipped: this account may not create links\n", skipped_links);
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
