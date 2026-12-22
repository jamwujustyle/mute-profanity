#define _POSIX_C_SOURCE 200809L

#include "texts.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"
#include "unicode.h"

#define MUTE_TEXTS_DEFINE
#include "texts_data.h"

#ifdef _WIN32
#include <windows.h>
#endif

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static bool begins(const char *text, const char *prefix)
{
    for (; *prefix; text++, prefix++)
        if (lower(*text) != *prefix)
            return false;
    return true;
}

mute_language mute_system_language(void)
{
    static const char *const variables[] = {"LC_ALL", "LC_MESSAGES", "LANGUAGE", "LANG"};
    for (size_t index = 0; index < sizeof(variables) / sizeof(variables[0]); index++) {
        const char *value = getenv(variables[index]);
        while (value && (*value == ' ' || *value == '\t'))
            value++;
        if (!value || !*value)
            continue;
        /* "C" and "POSIX", alone or with an encoding, name no language. */
        if ((begins(value, "c") && (!value[1] || value[1] == '.' || value[1] == ' '))
            || (begins(value, "posix") && (!value[5] || value[5] == '.' || value[5] == ' ')))
            continue;
        return begins(value, "ru") ? MUTE_LANGUAGE_RU : MUTE_LANGUAGE_EN;
    }
#ifdef _WIN32
    /* The primary language is the low ten bits; 0x19 is Russian. */
    if ((GetUserDefaultUILanguage() & 0x3FF) == 0x19)
        return MUTE_LANGUAGE_RU;
#endif
    return MUTE_LANGUAGE_EN;
}

mute_language mute_language_resolve(const char *choice)
{
    if (choice && !strcmp(choice, "en"))
        return MUTE_LANGUAGE_EN;
    if (choice && !strcmp(choice, "ru"))
        return MUTE_LANGUAGE_RU;
    return mute_system_language();
}

const char *mute_tr(mute_language language, mute_text_key key)
{
    return key < MUTE_T_COUNT ? mute_text_table[key][language == MUTE_LANGUAGE_RU] : "";
}

const char *mute_text_key_name(mute_text_key key)
{
    return key < MUTE_T_COUNT ? mute_text_names[key] : "";
}

mute_text_key mute_text_key_named(const char *name)
{
    for (int key = 0; key < MUTE_T_COUNT; key++)
        if (!strcmp(mute_text_names[key], name))
            return (mute_text_key)key;
    return MUTE_T_COUNT;
}

char *mute_tr_format(mute_language language, mute_text_key key, ...)
{
    enum { MAX_VALUES = 8 };
    const char *names[MAX_VALUES], *values[MAX_VALUES];
    size_t count = 0;
    va_list arguments;
    va_start(arguments, key);
    for (const char *name; count < MAX_VALUES && (name = va_arg(arguments, const char *)) != NULL; count++) {
        names[count] = name;
        values[count] = va_arg(arguments, const char *);
    }
    va_end(arguments);

    mute_buffer out = {0};
    for (const char *cursor = mute_tr(language, key); *cursor;) {
        const char *close = *cursor == '{' ? strchr(cursor, '}') : NULL;
        size_t found = count;
        if (close)
            for (found = 0; found < count; found++)
                if (strlen(names[found]) == (size_t)(close - cursor - 1)
                    && !strncmp(names[found], cursor + 1, (size_t)(close - cursor - 1)))
                    break;
        if (found < count) {
            mute_buffer_text(&out, values[found] ? values[found] : "");
            cursor = close + 1;
        } else {
            mute_buffer_append(&out, cursor++, 1);
        }
    }
    mute_buffer_append(&out, "", 1);
    return out.data;
}

char *mute_tr_rule(mute_language language, const mute_match *match)
{
    if (match->dictionary)
        return mute_tr_format(language, MUTE_T_RULE_DICTIONARY, "name", match->language, NULL);
    mute_text_key key = MUTE_T_RULE_CUSTOM;
    if (strcmp(match->category, "custom")) {
        char name[64];
        int written = snprintf(name, sizeof(name), "rule_%s_%s", match->language, match->category);
        mute_text_key named = written > 0 && (size_t)written < sizeof(name) ? mute_text_key_named(name) : MUTE_T_COUNT;
        if (named != MUTE_T_COUNT)
            key = named;
    }
    return mute_strdup(mute_tr(language, key));
}

mute_text_key mute_tr_word_issue(mute_word_issue issue)
{
    switch (issue) {
    case MUTE_WORD_TOO_LONG: return MUTE_T_WORD_TOO_LONG;
    case MUTE_WORD_SPACES: return MUTE_T_WORD_SPACES;
    case MUTE_WORD_ALLOW_STAR: return MUTE_T_WORD_ALLOW_STAR;
    case MUTE_WORD_STEM: return MUTE_T_WORD_STEM;
    case MUTE_WORD_NO_LETTERS: return MUTE_T_WORD_NO_LETTERS;
    case MUTE_WORD_TOO_MANY: return MUTE_T_WORD_TOO_MANY;
    default: return MUTE_T_COUNT;
    }
}
