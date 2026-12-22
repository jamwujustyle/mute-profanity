/* What the Windows keyboard guard does with each key. No Windows interface is
   used here, so this policy is checked on any system.

   While a word is being typed only a settled match reacts: one that no
   further letter could turn into an ordinary word. Anything else is judged
   when the word ends, at a boundary key or a mouse press.

   Only the current word is kept, never a log. `erase` counts previously
   forwarded single characters of the offending word; the matching key itself
   was never forwarded. A change of focus, a mouse press or an edit key
   forfeits the erase instead of risking text from an earlier context. */
#ifndef MUTE_WINDOWS_CONTROLLER_H
#define MUTE_WINDOWS_CONTROLLER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../core/matcher.h"

typedef enum {
    MUTE_KEY_TEXT,
    MUTE_KEY_MODIFIER,
    MUTE_KEY_BOUNDARY,
    MUTE_KEY_BACKSPACE,
    MUTE_KEY_NAVIGATION,
    MUTE_KEY_DEAD,
    MUTE_KEY_UNKNOWN
} mute_key_kind;

/* Where the keys are going: the foreground window, the control inside it and
   the keyboard layout. `known` is false when there is nothing to compare. */
typedef struct {
    bool known;
    uintptr_t window, control, layout;
} mute_focus;

enum { MUTE_KEY_TEXT_MAX = 8 };

typedef struct {
    mute_char text[MUTE_KEY_TEXT_MAX];   /* what the key types, as code points */
    size_t text_length;
    mute_key_kind key;
    mute_focus focus;
    bool down;
    bool shortcut;        /* Ctrl, Alt or the Windows key is held */
    bool injected;        /* sent by a program, not typed */
    bool private_field;   /* a password field */
    bool can_erase;
    bool emergency;       /* Ctrl+Shift+F12 */
} mute_key_event;

typedef struct {
    bool suppress;   /* do not pass the key on */
    int erase;       /* characters to remove from the field */
    int seconds;     /* length of the cooldown that has just started */
    bool pause;      /* the emergency pause was pressed */
    bool reload;     /* a good moment to look for changed settings */
} mute_decision;

typedef struct {
    const mute_settings *settings;   /* borrowed, with the matcher */
    mute_matcher *matcher;
    mute_cooldown cooldown;
    double local_pause_until;        /* an emergency pause, kept even if saving it failed */
    mute_text text;                  /* the word being typed */
    mute_focus focus;
    bool erasable, suspended;
} mute_controller;

/* `settings` and `matcher` are borrowed and must outlive their use here. */
void mute_controller_init(mute_controller *controller, const mute_settings *settings, mute_matcher *matcher);
void mute_controller_free(mute_controller *controller);
/* Swap in new rules. `explicit_refresh` is a settings command, the only thing
   that acknowledges a deliberate Resume; a reload after a typed word keeps an
   emergency pause whose saving failed. */
void mute_controller_update(mute_controller *controller, const mute_settings *settings, mute_matcher *matcher,
                            bool explicit_refresh, double wall_time);
void mute_controller_reset(mute_controller *controller);
bool mute_controller_active(const mute_controller *controller, double wall_time);
bool mute_controller_blocking(const mute_controller *controller, double now, double wall_time);
mute_decision mute_controller_key(mute_controller *controller, const mute_key_event *event, double now, double wall_time);
/* A mouse press ends the word as a boundary key does. It may be on a Send
   button, so an unsafe word is rejected before the press reaches the program. */
mute_decision mute_controller_pointer(mute_controller *controller, mute_focus focus, bool can_erase, double now,
                                      double wall_time);

#endif
