/* A small regular-expression matcher for the built-in rules.

   It answers one question: does the whole text belong to the pattern's
   language? That makes it independent of greedy/lazy and alternation order,
   so it agrees with any correct engine, including the one the rules were
   written for. Time is linear in the text: there is no backtracking.

   Supported: literals, [classes] with ranges, (?:groups), alternation, and
   the quantifiers ? * + {m} {m,} {m,n}. A trailing \Z is accepted. */
#ifndef MUTE_RX_H
#define MUTE_RX_H

#include "unicode.h"

typedef struct mute_rx mute_rx;

/* NULL when the pattern is not valid UTF-8 or uses unsupported syntax. */
mute_rx *mute_rx_compile(const char *pattern);
void mute_rx_free(mute_rx *rx);
bool mute_rx_fullmatch(mute_rx *rx, const mute_char *text, size_t length);

#endif
