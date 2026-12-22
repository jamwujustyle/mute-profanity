#include "config.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "files.h"
#include "json.h"
#include "unicode.h"

enum { MAX_CONFIG_BYTES = 1024 * 1024 };

void mute_settings_defaults(mute_settings *settings)
{
    memset(settings, 0, sizeof(*settings));
    settings->enabled = true;
    settings->cooldown_seconds = MUTE_COOLDOWN_DEFAULT;
    settings->escalate = true;
    settings->filter_en = true;
    settings->filter_ru = true;
    settings->beep = true;
    settings->instant_trigger = true;
    settings->erase_blocked = true;
    settings->track_stats = true;
    settings->pause_minutes = MUTE_PAUSE_DEFAULT;
    strcpy(settings->ui_language, "auto");
}

static void free_words(char **words, size_t count)
{
    for (size_t index = 0; index < count; index++)
        free(words[index]);
    free(words);
}

void mute_settings_free(mute_settings *settings)
{
    free_words(settings->allow_words, settings->allow_count);
    free_words(settings->extra_words, settings->extra_count);
    settings->allow_words = settings->extra_words = NULL;
    settings->allow_count = settings->extra_count = 0;
}

void mute_settings_set_words(char ***list, size_t *count, const char *const *words, size_t word_count)
{
    char **copies = word_count ? mute_alloc(word_count * sizeof(char *)) : NULL;
    for (size_t index = 0; index < word_count; index++)
        copies[index] = mute_strdup(words[index]);
    free_words(*list, *count);
    *list = copies;
    *count = word_count;
}

void mute_settings_copy(mute_settings *target, const mute_settings *source)
{
    *target = *source;
    target->allow_words = target->extra_words = NULL;
    target->allow_count = target->extra_count = 0;
    mute_settings_set_words(&target->allow_words, &target->allow_count,
                            (const char *const *)source->allow_words, source->allow_count);
    mute_settings_set_words(&target->extra_words, &target->extra_count,
                            (const char *const *)source->extra_words, source->extra_count);
}

/* The first 1,000 entries: trimmed, between 1 and 128 characters, each once. */
static void clean_words(char ***list, size_t *count)
{
    size_t limit = *count < MUTE_MAX_WORDS ? *count : MUTE_MAX_WORDS, kept = 0;
    mute_text decoded = {0};
    for (size_t index = 0; index < *count; index++) {
        char *word = (*list)[index];
        (*list)[index] = NULL;
        if (index >= limit) {
            free(word);
            continue;
        }
        mute_utf8_decode(word, strlen(word), &decoded);
        free(word);
        size_t start = 0, end = decoded.length;
        while (start < end && mute_isspace(decoded.data[start]))
            start++;
        while (end > start && mute_isspace(decoded.data[end - 1]))
            end--;
        if (end == start || end - start > MUTE_MAX_WORD_CHARACTERS)
            continue;
        char *trimmed = mute_utf8_string(decoded.data + start, end - start);
        bool repeated = false;
        for (size_t earlier = 0; earlier < kept && !repeated; earlier++)
            repeated = !strcmp((*list)[earlier], trimmed);
        if (repeated)
            free(trimmed);
        else
            (*list)[kept++] = trimmed;
    }
    mute_text_free(&decoded);
    *count = kept;
}

static int clamp(long long value, int low, int high)
{
    return value < low ? low : value > high ? high : (int)value;
}

void mute_settings_validate(mute_settings *settings)
{
    settings->cooldown_seconds = clamp(settings->cooldown_seconds, MUTE_COOLDOWN_MIN, MUTE_COOLDOWN_MAX);
    settings->pause_minutes = clamp(settings->pause_minutes, MUTE_PAUSE_MIN, MUTE_PAUSE_MAX);
    if (strcmp(settings->ui_language, "en") && strcmp(settings->ui_language, "ru"))
        strcpy(settings->ui_language, "auto");
    if (!isfinite(settings->paused_until) || settings->paused_until < 0)
        settings->paused_until = 0;
    clean_words(&settings->allow_words, &settings->allow_count);
    clean_words(&settings->extra_words, &settings->extra_count);
}

static void read_flag(const mute_json *data, const char *key, bool *flag)
{
    const mute_json *value = mute_json_get(data, key);
    if (value && value->type == MUTE_JSON_BOOL)
        *flag = value->boolean;
}

static int read_whole(const mute_json *data, const char *key, int fallback, int low, int high)
{
    const mute_json *value = mute_json_get(data, key);
    if (value && value->type == MUTE_JSON_NUMBER && value->integer)
        return clamp(value->whole, low, high);
    return clamp(fallback, low, high);
}

static void read_words(const mute_json *data, const char *key, char ***list, size_t *count)
{
    const mute_json *value = mute_json_get(data, key);
    if (!value || value->type != MUTE_JSON_ARRAY)
        return;
    size_t limit = value->count < MUTE_MAX_WORDS ? value->count : MUTE_MAX_WORDS, kept = 0;
    char **words = limit ? mute_alloc(limit * sizeof(char *)) : NULL;
    for (size_t index = 0; index < limit; index++)
        if (value->items[index]->type == MUTE_JSON_STRING)
            words[kept++] = mute_strdup(value->items[index]->string);
    *list = words;
    *count = kept;
    clean_words(list, count);
}

void mute_settings_parse(mute_settings *settings, const char *text, size_t length)
{
    mute_settings_defaults(settings);
    mute_json *data = mute_json_parse(text, length);
    if (!data || data->type != MUTE_JSON_OBJECT) {
        mute_json_free(data);
        return;
    }
    read_flag(data, "enabled", &settings->enabled);
    read_flag(data, "instant_trigger", &settings->instant_trigger);
    read_flag(data, "escalate", &settings->escalate);
    read_flag(data, "filter_en", &settings->filter_en);
    read_flag(data, "filter_ru", &settings->filter_ru);
    read_flag(data, "beep", &settings->beep);
    read_flag(data, "filter_abbreviations", &settings->filter_abbreviations);
    read_flag(data, "erase_blocked", &settings->erase_blocked);
    read_flag(data, "track_stats", &settings->track_stats);
    settings->cooldown_seconds = read_whole(data, "cooldown_seconds", MUTE_COOLDOWN_DEFAULT,
                                            MUTE_COOLDOWN_MIN, MUTE_COOLDOWN_MAX);
    settings->pause_minutes = read_whole(data, "pause_minutes", MUTE_PAUSE_DEFAULT, MUTE_PAUSE_MIN, MUTE_PAUSE_MAX);
    const mute_json *paused = mute_json_get(data, "paused_until");
    if (paused && paused->type == MUTE_JSON_NUMBER && isfinite(paused->number) && paused->number > 0)
        settings->paused_until = paused->number;
    const mute_json *language = mute_json_get(data, "ui_language");
    if (language && language->type == MUTE_JSON_STRING
            && (!strcmp(language->string, "en") || !strcmp(language->string, "ru")))
        strcpy(settings->ui_language, language->string);
    read_words(data, "allow_words", &settings->allow_words, &settings->allow_count);
    read_words(data, "extra_words", &settings->extra_words, &settings->extra_count);
    mute_json_free(data);
}

static void format_flag(mute_buffer *out, const char *key, bool value)
{
    mute_buffer_format(out, "  \"%s\": %s,\n", key, value ? "true" : "false");
}

static void format_words(mute_buffer *out, const char *key, char **words, size_t count)
{
    mute_buffer_format(out, "  \"%s\": [", key);
    for (size_t index = 0; index < count; index++) {
        mute_buffer_text(out, index ? ",\n    " : "\n    ");
        mute_buffer_json_string(out, words[index]);
    }
    mute_buffer_text(out, count ? "\n  ],\n" : "],\n");
}

char *mute_settings_format(const mute_settings *source)
{
    mute_settings settings;
    mute_settings_copy(&settings, source);
    mute_settings_validate(&settings);
    mute_buffer out = {0};
    mute_buffer_text(&out, "{\n");
    format_flag(&out, "enabled", settings.enabled);
    mute_buffer_format(&out, "  \"cooldown_seconds\": %d,\n", settings.cooldown_seconds);
    format_flag(&out, "escalate", settings.escalate);
    format_flag(&out, "filter_en", settings.filter_en);
    format_flag(&out, "filter_ru", settings.filter_ru);
    format_flag(&out, "beep", settings.beep);
    format_words(&out, "allow_words", settings.allow_words, settings.allow_count);
    format_words(&out, "extra_words", settings.extra_words, settings.extra_count);
    mute_buffer_text(&out, "  \"paused_until\": ");
    mute_buffer_json_double(&out, settings.paused_until);
    mute_buffer_text(&out, ",\n");
    format_flag(&out, "instant_trigger", settings.instant_trigger);
    format_flag(&out, "filter_abbreviations", settings.filter_abbreviations);
    format_flag(&out, "erase_blocked", settings.erase_blocked);
    format_flag(&out, "track_stats", settings.track_stats);
    mute_buffer_format(&out, "  \"pause_minutes\": %d,\n", settings.pause_minutes);
    mute_buffer_text(&out, "  \"ui_language\": ");
    mute_buffer_json_string(&out, settings.ui_language);
    mute_buffer_text(&out, "\n}\n");
    mute_settings_free(&settings);
    return out.data;
}

void mute_settings_load(mute_settings *settings)
{
    char *path = mute_config_path(), *data;
    size_t length;
    if (mute_file_read(path, MAX_CONFIG_BYTES, true, &data, &length) == MUTE_FILE_OK) {
        mute_settings_parse(settings, data, length);
        free(data);
    } else {
        mute_settings_defaults(settings);
    }
    free(path);
}

bool mute_settings_save(const mute_settings *settings)
{
    char *path = mute_config_path(), *text = mute_settings_format(settings);
    /* Atomic replace lets file watchers and readers see only complete settings. */
    bool saved = mute_file_write(path, ".config-", text, strlen(text));
    free(text);
    free(path);
    return saved;
}
