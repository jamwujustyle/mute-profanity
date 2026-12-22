/* Client of the optional GNOME Shell extension that shows the cooldown over
   the whole desktop. Every call fails quietly when the extension is absent. */
#ifndef MUTE_MODAL_H
#define MUTE_MODAL_H

#include <stdbool.h>

#define MUTE_MODAL_UUID "mute-profanity@local"
#define MUTE_MODAL_BUS_NAME "org.gnome.Shell"
#define MUTE_MODAL_OBJECT_PATH "/org/gnome/Shell/Extensions/MuteProfanity"
#define MUTE_MODAL_INTERFACE "org.gnome.Shell.Extensions.MuteProfanity"
enum { MUTE_MODAL_TIMEOUT_MS = 400 };

/* What the cooldown page shows besides its countdown. Numbers only: no
   typed text ever leaves the input method. */
typedef struct {
    unsigned strikes;        /* 1, or more in a run of quick repeats */
    unsigned base_seconds;   /* the cooldown before any lengthening */
    bool counted;            /* whether the counters below are kept */
    unsigned long today, week, best_clean_days, total;
} mute_modal_details;

/* Show the Shell's own modal; false tells the caller to use its fallback.
   `details` may be NULL. An extension from before the details still shows
   the cooldown, without them. */
bool mute_modal_show(double seconds, const mute_modal_details *details);
/* Release a modal that is showing, when the filter is paused or switched off. */
bool mute_modal_hide(void);
/* Whether the Shell has loaded the extension. Read-only. */
bool mute_modal_available(void);
/* List the staged extension as enabled and ask the Shell to load it. A newly
   staged extension loads at the next sign-in; true once it is loaded. */
bool mute_modal_request_enable(void);
/* Release the modal and take the extension off the Shell's enabled list. */
void mute_modal_disable(void);

#endif
