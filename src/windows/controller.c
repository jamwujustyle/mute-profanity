#include "controller.h"

#include <string.h>

void mute_controller_init(mute_controller *controller, const mute_settings *settings, mute_matcher *matcher)
{
    memset(controller, 0, sizeof(*controller));
    controller->settings = settings;
    controller->matcher = matcher;
    mute_cooldown_init(&controller->cooldown);
    controller->erasable = true;
}

void mute_controller_free(mute_controller *controller) { mute_text_free(&controller->text); }

void mute_controller_reset(mute_controller *controller)
{
    mute_text_clear(&controller->text);
    memset(&controller->focus, 0, sizeof(controller->focus));
    controller->erasable = true;
    controller->suspended = false;
}

void mute_controller_update(mute_controller *controller, const mute_settings *settings, mute_matcher *matcher,
                            bool explicit_refresh, double wall_time)
{
    controller->settings = settings;
    controller->matcher = matcher;
    if (explicit_refresh && settings->paused_until <= wall_time)
        controller->local_pause_until = 0;
    if (!settings->enabled || settings->paused_until > wall_time)
        mute_cooldown_cancel(&controller->cooldown);
}

bool mute_controller_active(const mute_controller *controller, double wall_time)
{
    return controller->settings->enabled && controller->settings->paused_until <= wall_time
           && controller->local_pause_until <= wall_time;
}

bool mute_controller_blocking(const mute_controller *controller, double now, double wall_time)
{
    return mute_controller_active(controller, wall_time) && mute_cooldown_remaining(&controller->cooldown, now) > 0;
}

static bool same_focus(const mute_focus *left, const mute_focus *right)
{
    if (!left->known || !right->known)
        return left->known == right->known;
    return left->window == right->window && left->control == right->control && left->layout == right->layout;
}

/* Start the cooldown and say how much of the field to erase. The last
   `withheld` characters of the judged run were never forwarded; `trailing`
   forwarded characters follow it. */
static mute_decision reject(mute_controller *controller, const mute_key_event *event, double now,
                            const mute_char *judged, size_t length, size_t withheld, size_t trailing)
{
    mute_decision decision = {.suppress = true, .reload = true};
    const mute_settings *settings = controller->settings;
    if (settings->erase_blocked && controller->erasable && event->can_erase && !event->shortcut
        && same_focus(&controller->focus, &event->focus)) {
        size_t offending = mute_matcher_offending_length(controller->matcher, judged, length);
        decision.erase = (int)((offending > withheld ? offending - withheld : 0) + trailing);
    }
    decision.seconds = mute_cooldown_hit(&controller->cooldown, settings, now);
    mute_controller_reset(controller);
    return decision;
}

mute_decision mute_controller_pointer(mute_controller *controller, mute_focus focus, bool can_erase, double now,
                                      double wall_time)
{
    mute_decision decision = {0};
    if (mute_controller_blocking(controller, now, wall_time)) {
        mute_controller_reset(controller);
        decision.suppress = true;
        return decision;
    }
    if (controller->text.length && mute_controller_active(controller, wall_time)
        && mute_matcher_detect(controller->matcher, controller->text.data, controller->text.length)) {
        mute_key_event event = {.key = MUTE_KEY_BOUNDARY, .focus = focus, .down = true, .can_erase = can_erase};
        return reject(controller, &event, now, controller->text.data, controller->text.length, 0, 0);
    }
    mute_controller_reset(controller);
    return decision;
}

static bool all_space(const mute_key_event *event)
{
    for (size_t index = 0; index < event->text_length; index++)
        if (!mute_isspace(event->text[index]))
            return false;
    return event->text_length > 0;
}

mute_decision mute_controller_key(mute_controller *controller, const mute_key_event *event, double now, double wall_time)
{
    mute_decision decision = {0};
    const mute_settings *settings = controller->settings;
    mute_matcher *matcher = controller->matcher;
    mute_text *text = &controller->text;
    if (event->emergency && event->down) {
        controller->local_pause_until = wall_time + settings->pause_minutes * 60.0;
        mute_cooldown_cancel(&controller->cooldown);
        mute_controller_reset(controller);
        decision.suppress = decision.pause = true;
        return decision;
    }
    if (!event->down)
        return decision;
    if (mute_controller_blocking(controller, now, wall_time)) {
        mute_controller_reset(controller);
        decision.suppress = decision.reload = true;
        return decision;
    }
    if (!mute_controller_active(controller, wall_time) || event->private_field || event->injected) {
        mute_controller_reset(controller);
        decision.reload = !event->private_field && !event->injected;
        return decision;
    }
    if (!same_focus(&event->focus, &controller->focus)) {
        mute_controller_reset(controller);
        controller->focus = event->focus;
    }
    /* A modifier alone does not move the caret: the word stays tracked until
       the actual shortcut, so that Ctrl+Enter cannot slip past the check. */
    if (event->key == MUTE_KEY_MODIFIER)
        return decision;
    if (event->key == MUTE_KEY_BOUNDARY || all_space(event)) {
        if (text->length && mute_matcher_detect(matcher, text->data, text->length))
            return reject(controller, event, now, text->data, text->length, 0, 0);
        mute_controller_reset(controller);
        decision.reload = true;
        return decision;
    }
    if (event->shortcut) {
        mute_controller_reset(controller);
        decision.reload = true;
        return decision;
    }
    if (event->key == MUTE_KEY_BACKSPACE) {
        if (text->length) {
            /* The Backspace itself is withheld: erase the offending word and
               the character this Backspace would have removed. */
            if (settings->instant_trigger && mute_matcher_typing(matcher, text->data, text->length - 1))
                return reject(controller, event, now, text->data, text->length - 1, 0, 1);
            text->length--;
        }
        return decision;
    }
    if (event->key == MUTE_KEY_NAVIGATION || event->key == MUTE_KEY_DEAD || event->key == MUTE_KEY_UNKNOWN) {
        mute_controller_reset(controller);
        decision.reload = true;
        return decision;
    }
    /* One character of the basic plane that is no mark has a predictable
       Backspace in ordinary text fields. Anything else ends the tracking,
       ligatures and surrogate pairs included. */
    if (event->text_length != 1 || event->text[0] > 0xFFFF) {
        mute_controller_reset(controller);
        return decision;
    }
    unsigned category = mute_category(event->text[0]);
    if (category <= MUTE_CS || (category >= MUTE_MC && category <= MUTE_MN) || category >= MUTE_ZL) {
        mute_controller_reset(controller);
        return decision;
    }
    if (controller->suspended)
        return decision;
    if (text->length >= MUTE_MAX_COMPOSITION) {
        mute_text_clear(text);
        controller->erasable = false;
        controller->suspended = true;
        return decision;
    }
    bool was_empty = !text->length;
    mute_text_push(text, event->text[0]);
    if (settings->instant_trigger && mute_matcher_typing(matcher, text->data, text->length))
        return reject(controller, event, now, text->data, text->length, 1, 0);
    controller->focus = event->focus;
    controller->erasable = controller->erasable && event->can_erase && event->focus.known;
    decision.reload = was_empty;
    return decision;
}
