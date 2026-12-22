/* Small, validated user configuration. Never stores typed text. */
#ifndef MUTE_CONFIG_H
#define MUTE_CONFIG_H

#include <stdbool.h>
#include <stddef.h>

enum {
    MUTE_MAX_WORDS = 1000,
    MUTE_MAX_WORD_CHARACTERS = 128,
    MUTE_COOLDOWN_DEFAULT = 8, MUTE_COOLDOWN_MIN = 3, MUTE_COOLDOWN_MAX = 60,
    MUTE_PAUSE_DEFAULT = 5, MUTE_PAUSE_MIN = 1, MUTE_PAUSE_MAX = 120
};

typedef struct {
    bool enabled;
    int cooldown_seconds;
    bool escalate, filter_en, filter_ru, beep;
    char **allow_words;
    size_t allow_count;
    char **extra_words;
    size_t extra_count;
    double paused_until;        /* seconds since the epoch; 0 when not paused */
    bool instant_trigger, filter_abbreviations, erase_blocked, track_stats;
    int pause_minutes;
    char ui_language[8];        /* "auto", "en" or "ru" */
} mute_settings;

void mute_settings_defaults(mute_settings *settings);
void mute_settings_free(mute_settings *settings);
void mute_settings_copy(mute_settings *target, const mute_settings *source);
/* Replace one of the two word lists with copies of `words`. */
void mute_settings_set_words(char ***list, size_t *count, const char *const *words, size_t word_count);

/* Bring every field into its permitted range, as loading does. */
void mute_settings_validate(mute_settings *settings);
/* Settings from JSON text; anything missing or malformed takes its default. */
void mute_settings_parse(mute_settings *settings, const char *text, size_t length);
char *mute_settings_format(const mute_settings *settings);

/* A missing, oversized or damaged file gives the defaults. */
void mute_settings_load(mute_settings *settings);
bool mute_settings_save(const mute_settings *settings);

#endif
