/* Reversible activation of the input sources and read-only readiness checks.

   Turning the filter on replaces the ordinary US and RU keyboard sources of
   GNOME with the Mute ones, in place; turning it off puts them back. Other
   layouts and the order of all of them are kept. */
#ifndef MUTE_DESKTOP_H
#define MUTE_DESKTOP_H

#include <gio/gio.h>
#include <stdbool.h>

#include "../core/texts.h"

#define MUTE_IBUS_SERVICE "org.freedesktop.IBus.session.GNOME.service"

typedef enum {
    MUTE_DESKTOP_UNAVAILABLE,
    MUTE_DESKTOP_REQUIRES_LOAD,
    MUTE_DESKTOP_REQUIRES_SETUP,
    MUTE_DESKTOP_ORDINARY_SOURCE,
    MUTE_DESKTOP_SOURCE_ACTIVE
} mute_desktop_code;

typedef struct {
    mute_desktop_code code;
    const char *message_ru;   /* the precise reason, as the Russian window shows it */
    char *sources;            /* the configured sources, printable; may be NULL */
    char *global_engine;      /* the input method IBus is using now; may be NULL */
    bool engines_ready;       /* IBus knows both Mute engines */
} mute_desktop_status;

/* What is actually set up, without changing any desktop state. */
void mute_desktop_inspect(mute_desktop_status *status);
void mute_desktop_status_clear(mute_desktop_status *status);
const char *mute_desktop_code_name(mute_desktop_code code);
/* The status in the given interface language. */
const char *mute_desktop_message(const mute_desktop_status *status, mute_language language);

/* Each returns a process exit status and prints what it did, or why not. */
int mute_desktop_enable(void);
int mute_desktop_disable(void);
/* Put the ordinary sources back without printing; false when GNOME refused. */
bool mute_desktop_restore_sources(GError **error);

/* The source list after turning the filter on or off: each ordinary source
   becomes its Mute counterpart, or the reverse, in place and without
   repeats. With `ensure`, both Mute sources are present at the end. A new
   floating value of type a(ss). */
GVariant *mute_desktop_map_sources(GVariant *sources, gboolean enable, gboolean ensure);

#endif
