/* Optional, lazily loaded XKB dead-key and Compose support.

   The system's locale Compose table supplies the sequences, including user
   extensions supported by libxkbcommon. Nothing is loaded until a dead key or
   the Compose key is actually used: ordinary typing never needs the library. */
#ifndef MUTE_COMPOSE_H
#define MUTE_COMPOSE_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MUTE_COMPOSE_NOTHING,
    MUTE_COMPOSE_COMPOSING,
    MUTE_COMPOSE_COMPOSED,
    MUTE_COMPOSE_CANCELLED,
    MUTE_COMPOSE_FAILED      /* the library answered something unknown */
} mute_compose_status;

enum { MUTE_COMPOSE_MAX_UTF8 = 256 };

typedef struct mute_composer mute_composer;

/* The X11 Compose key and the standard and extended dead-key ranges. */
static inline bool mute_is_compose_start(uint32_t keyval)
{
    return keyval == 0xFF20 || (keyval >= 0xFE50 && keyval <= 0xFE6F) || (keyval >= 0xFE80 && keyval <= 0xFE8C);
}

/* One native context, locale table and composition state. NULL when
   libxkbcommon or a Compose table is not available. */
mute_composer *mute_composer_new(void);
void mute_composer_free(mute_composer *composer);
bool mute_composer_composing(const mute_composer *composer);
/* Feed one key. On MUTE_COMPOSE_COMPOSED, `text` holds the completed UTF-8
   text; partial sequences are never reported. Output that would need
   MUTE_COMPOSE_MAX_UTF8 bytes or more is cancelled, not truncated. */
mute_compose_status mute_composer_feed(mute_composer *composer, uint32_t keyval, char text[MUTE_COMPOSE_MAX_UTF8]);
void mute_composer_reset(mute_composer *composer);

#endif
