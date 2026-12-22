/* Shared checks for the two personal lists: allowed words and blocked words. */
#ifndef MUTE_WORDS_H
#define MUTE_WORDS_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    MUTE_WORD_OK,
    MUTE_WORD_TOO_LONG,
    MUTE_WORD_SPACES,
    MUTE_WORD_ALLOW_STAR,
    MUTE_WORD_STEM,
    MUTE_WORD_NO_LETTERS,
    MUTE_WORD_TOO_MANY
} mute_word_issue;

/* The name used for the interface texts: "too_long", "spaces" and so on. */
const char *mute_word_issue_code(mute_word_issue issue);
/* The reason a word cannot be saved, or MUTE_WORD_OK. */
mute_word_issue mute_word_check(const char *word, bool blocked);
/* Trimmed, lower-case, unique words in their original order. On success
   `words` receives an allocated list; free it with mute_words_free. */
mute_word_issue mute_words_clean(const char *const *entries, size_t count, bool blocked,
                                 char ***words, size_t *word_count);
void mute_words_free(char **words, size_t count);

#endif
