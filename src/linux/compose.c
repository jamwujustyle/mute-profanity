#define _POSIX_C_SOURCE 200809L

#include "compose.h"

#include <dlfcn.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>

#include "../core/unicode.h"

/* The few libxkbcommon entry points used, resolved when first needed. */
static struct {
    void *library;
    bool tried;
    void *(*context_new)(int flags);
    void (*context_unref)(void *context);
    void *(*table_new_from_locale)(void *context, const char *locale, int flags);
    void (*table_unref)(void *table);
    void *(*state_new)(void *table, int flags);
    void (*state_unref)(void *state);
    int (*state_feed)(void *state, uint32_t keysym);
    int (*state_get_status)(void *state);
    int (*state_get_utf8)(void *state, char *buffer, size_t size);
    void (*state_reset)(void *state);
} xkb;

struct mute_composer {
    void *context, *table, *state;
};

static bool resolve(void *target, const char *name)
{
    /* dlsym returns an object pointer; copying its bytes avoids a cast that
       ISO C does not define. */
    void *symbol = dlsym(xkb.library, name);
    memcpy(target, &symbol, sizeof(symbol));
    return symbol != NULL;
}

static bool load_library(void)
{
    if (xkb.tried)
        return xkb.library != NULL;
    xkb.tried = true;
    xkb.library = dlopen("libxkbcommon.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!xkb.library)
        return false;
    bool complete = resolve(&xkb.context_new, "xkb_context_new")
                    && resolve(&xkb.context_unref, "xkb_context_unref")
                    && resolve(&xkb.table_new_from_locale, "xkb_compose_table_new_from_locale")
                    && resolve(&xkb.table_unref, "xkb_compose_table_unref")
                    && resolve(&xkb.state_new, "xkb_compose_state_new")
                    && resolve(&xkb.state_unref, "xkb_compose_state_unref")
                    && resolve(&xkb.state_feed, "xkb_compose_state_feed")
                    && resolve(&xkb.state_get_status, "xkb_compose_state_get_status")
                    && resolve(&xkb.state_get_utf8, "xkb_compose_state_get_utf8")
                    && resolve(&xkb.state_reset, "xkb_compose_state_reset");
    if (!complete) {
        dlclose(xkb.library);
        xkb.library = NULL;
    }
    return complete;
}

mute_composer *mute_composer_new(void)
{
    if (!load_library())
        return NULL;
    mute_composer *composer = mute_alloc(sizeof(*composer));
    memset(composer, 0, sizeof(*composer));
    composer->context = xkb.context_new(0);
    if (composer->context) {
        const char *preferred = setlocale(LC_CTYPE, NULL);
        const char *candidates[2] = {preferred && *preferred ? preferred : "C.UTF-8", "C.UTF-8"};
        for (int index = 0; index < 2 && !composer->table; index++)
            if (index == 0 || strcmp(candidates[0], candidates[1]))
                composer->table = xkb.table_new_from_locale(composer->context, candidates[index], 0);
    }
    if (composer->table)
        composer->state = xkb.state_new(composer->table, 0);
    if (!composer->state) {
        mute_composer_free(composer);
        return NULL;
    }
    return composer;
}

void mute_composer_free(mute_composer *composer)
{
    if (!composer)
        return;
    if (composer->state)
        xkb.state_unref(composer->state);
    if (composer->table)
        xkb.table_unref(composer->table);
    if (composer->context)
        xkb.context_unref(composer->context);
    free(composer);
}

bool mute_composer_composing(const mute_composer *composer)
{
    return composer && xkb.state_get_status(composer->state) == MUTE_COMPOSE_COMPOSING;
}

void mute_composer_reset(mute_composer *composer)
{
    if (composer)
        xkb.state_reset(composer->state);
}

mute_compose_status mute_composer_feed(mute_composer *composer, uint32_t keyval, char text[MUTE_COMPOSE_MAX_UTF8])
{
    text[0] = '\0';
    int status = xkb.state_get_status(composer->state);
    /* A finished or cancelled sequence stays readable until the next key. */
    if (status == MUTE_COMPOSE_COMPOSED || status == MUTE_COMPOSE_CANCELLED)
        xkb.state_reset(composer->state);
    xkb.state_feed(composer->state, keyval);
    status = xkb.state_get_status(composer->state);
    if (status < MUTE_COMPOSE_NOTHING || status > MUTE_COMPOSE_CANCELLED) {
        xkb.state_reset(composer->state);
        return MUTE_COMPOSE_FAILED;
    }
    if (status != MUTE_COMPOSE_COMPOSED)
        return (mute_compose_status)status;
    int required = xkb.state_get_utf8(composer->state, NULL, 0);
    if (required <= 0 || required >= MUTE_COMPOSE_MAX_UTF8
        || xkb.state_get_utf8(composer->state, text, MUTE_COMPOSE_MAX_UTF8) != required
        || !mute_utf8_valid(text, (size_t)required)) {
        text[0] = '\0';
        xkb.state_reset(composer->state);
        return MUTE_COMPOSE_CANCELLED;
    }
    return MUTE_COMPOSE_COMPOSED;
}
