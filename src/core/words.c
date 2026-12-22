#include "words.h"

#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "detector.h"
#include "unicode.h"

const char *mute_word_issue_code(mute_word_issue issue)
{
    static const char *const codes[] = {"", "too_long", "spaces", "allow_star", "stem", "no_letters", "too_many"};
    return codes[issue];
}

static mute_word_issue check(const mute_char *word, size_t length, bool blocked)
{
    bool spaces = false, star = false, letters = false;
    for (size_t index = 0; index < length; index++) {
        spaces = spaces || mute_isspace(word[index]);
        star = star || word[index] == '*';
        letters = letters || mute_isalnum(word[index]);
    }
    if (length > MUTE_MAX_WORD_CHARACTERS)
        return MUTE_WORD_TOO_LONG;
    if (spaces)
        return MUTE_WORD_SPACES;
    if (star && !blocked)
        return MUTE_WORD_ALLOW_STAR;
    if (star && !mute_stem_of(word, length, NULL))
        return MUTE_WORD_STEM;
    return letters ? MUTE_WORD_OK : MUTE_WORD_NO_LETTERS;
}

mute_word_issue mute_word_check(const char *word, bool blocked)
{
    mute_text decoded = {0};
    mute_utf8_decode(word, strlen(word), &decoded);
    mute_word_issue issue = check(decoded.data, decoded.length, blocked);
    mute_text_free(&decoded);
    return issue;
}

void mute_words_free(char **words, size_t count)
{
    for (size_t index = 0; index < count; index++)
        free(words[index]);
    free(words);
}

mute_word_issue mute_words_clean(const char *const *entries, size_t count, bool blocked,
                                 char ***words, size_t *word_count)
{
    char **cleaned = count ? mute_alloc(count * sizeof(char *)) : NULL;
    size_t kept = 0;
    mute_text decoded = {0}, folded = {0};
    mute_word_issue issue = MUTE_WORD_OK;
    for (size_t index = 0; index < count; index++) {
        mute_utf8_decode(entries[index], strlen(entries[index]), &decoded);
        size_t start = 0, end = decoded.length;
        while (start < end && mute_isspace(decoded.data[start]))
            start++;
        while (end > start && mute_isspace(decoded.data[end - 1]))
            end--;
        if (start == end)
            continue;
        mute_casefold(decoded.data + start, end - start, &folded);
        char *word = mute_utf8_string(folded.data, folded.length);
        bool repeated = false;
        for (size_t earlier = 0; earlier < kept && !repeated; earlier++)
            repeated = !strcmp(cleaned[earlier], word);
        if (repeated)
            free(word);
        else
            cleaned[kept++] = word;
    }
    if (kept > MUTE_MAX_WORDS)
        issue = MUTE_WORD_TOO_MANY;
    for (size_t index = 0; index < kept && issue == MUTE_WORD_OK; index++)
        issue = mute_word_check(cleaned[index], blocked);
    mute_text_free(&decoded);
    mute_text_free(&folded);
    if (issue != MUTE_WORD_OK) {
        mute_words_free(cleaned, kept);
        cleaned = NULL;
        kept = 0;
    }
    *words = cleaned;
    *word_count = kept;
    return issue;
}
