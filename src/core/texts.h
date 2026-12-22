/* Interface texts in English and Russian.

   The language comes from the ui_language setting; "auto" follows the system
   language. The cooldown screen stays English on purpose. */
#ifndef MUTE_TEXTS_H
#define MUTE_TEXTS_H

#include "detector.h"
#include "texts_data.h"
#include "words.h"

typedef enum { MUTE_LANGUAGE_EN, MUTE_LANGUAGE_RU } mute_language;

/* Russian when the system interface is Russian, otherwise English. */
mute_language mute_system_language(void);
/* "en" or "ru" as given; anything else follows the system. */
mute_language mute_language_resolve(const char *choice);

const char *mute_tr(mute_language language, mute_text_key key);
/* The text with its {name} places filled in. The arguments after `key` are
   pairs of name and value, ended by NULL. Allocated. */
char *mute_tr_format(mute_language language, mute_text_key key, ...);
/* The name of the rule behind a match, without repeating the typed text. Allocated. */
char *mute_tr_rule(mute_language language, const mute_match *match);
/* The text that explains why a personal word cannot be saved. */
mute_text_key mute_tr_word_issue(mute_word_issue issue);
/* The key with this name, or MUTE_T_COUNT; and the name of a key. */
mute_text_key mute_text_key_named(const char *name);
const char *mute_text_key_name(mute_text_key key);

#endif
