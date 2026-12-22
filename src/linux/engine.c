/* Transparent IBus key guard. Safe keys keep their native application flow.

   The engine never commits ordinary text and never shows a preedit: it
   watches the keys of the current word, and withholds only the key that
   completes a blocked word. The word is kept in memory until its boundary
   and is never written anywhere. */
#define _POSIX_C_SOURCE 200809L

#include <glib-unix.h>
#include <ibus.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../core/config.h"
#include "../core/files.h"
#include "../core/matcher.h"
#include "../core/stats.h"
#include "../core/unicode.h"
#include "../core/wordlists.h"
#include "compose.h"
#include "modal.h"

#define MUTE_ENGINE_BUS_NAME "org.freedesktop.IBus.MuteProfanity"
#define MUTE_POPUP_PROGRAM "mute-settings"

static const char *const ENGINE_NAMES[] = {"mute-en", "mute-ru"};

#define SHORTCUT_MASK \
    (IBUS_CONTROL_MASK | IBUS_MOD1_MASK | IBUS_MOD4_MASK | IBUS_SUPER_MASK | IBUS_HYPER_MASK | IBUS_META_MASK)

/* The cached report of the text around the cursor may predate the last key.
   Look again after these delays, then give up and leave the field alone. */
static const guint ERASE_RECHECK_MS[] = {60, 180, 400};

typedef struct {
    IBusEngine parent;
    mute_composition composition;
    gboolean confidential;       /* a password, a number, an address: never tracked */
    guint capabilities;
    mute_composer *composer;
    guint tick_id;
    mute_char *erase_expected;   /* the word to delete once the application confirms it */
    gsize erase_length;
    guint erase_attempt;
    guint erase_timer;
    guint serial;
} MuteEngine;

typedef struct {
    IBusEngineClass parent;
} MuteEngineClass;

static GType mute_engine_get_type(void);
G_DEFINE_TYPE(MuteEngine, mute_engine, IBUS_TYPE_ENGINE)

/* One state for the process: every language engine shares the rules and the cooldown. */
static struct {
    mute_settings settings;
    mute_wordlists *lists;
    mute_matcher *matcher;
    mute_cooldown cooldown;
    GPtrArray *engines;
    gboolean popup;
    GPid popup_pid;
    guint reload_id;
    GFileMonitor *monitors[2];
    gulong generation;           /* counts rule reloads */
    guint serial;
    mute_text scratch;
} runtime;

static void engine_forget(MuteEngine *self);

/* ---- the shared state ---- */

static gboolean runtime_active(void)
{
    return runtime.settings.enabled && runtime.settings.paused_until <= mute_wall_clock();
}

static gboolean runtime_reload(gpointer unused)
{
    (void)unused;
    runtime.reload_id = 0;
    mute_settings_free(&runtime.settings);
    mute_settings_load(&runtime.settings);
    mute_wordlists_reload(runtime.lists);
    mute_matcher_free(runtime.matcher);
    runtime.matcher = mute_matcher_new(&runtime.settings, runtime.lists);
    runtime.generation++;
    if (!runtime_active()) {
        mute_cooldown_cancel(&runtime.cooldown);
        mute_modal_hide();
    }
    return G_SOURCE_REMOVE;
}

static void directory_changed(GFileMonitor *monitor, GFile *file, GFile *other, GFileMonitorEvent event, gpointer data)
{
    (void)monitor;
    (void)other;
    (void)event;
    (void)data;
    /* The counters live beside the settings but change no rule. */
    gchar *name = file ? g_file_get_basename(file) : NULL;
    gboolean counters = name && (!strcmp(name, MUTE_STATS_FILE) || g_str_has_prefix(name, MUTE_STATS_TEMPORARY));
    g_free(name);
    if (!counters && !runtime.reload_id)
        runtime.reload_id = g_idle_add(runtime_reload, NULL);
}

static void runtime_start(gboolean popup)
{
    runtime.popup = popup;
    runtime.engines = g_ptr_array_new();
    mute_cooldown_init(&runtime.cooldown);
    mute_settings_load(&runtime.settings);
    char *directories[2] = {mute_config_dir(), mute_wordlist_dir()};
    runtime.lists = mute_wordlists_new(directories[1]);
    mute_wordlists_reload(runtime.lists);
    runtime.matcher = mute_matcher_new(&runtime.settings, runtime.lists);
    for (int index = 0; index < 2; index++) {
        mute_directory_create(directories[index]);
        GFile *directory = g_file_new_for_path(directories[index]);
        runtime.monitors[index] = g_file_monitor_directory(directory, G_FILE_MONITOR_NONE, NULL, NULL);
        if (runtime.monitors[index])
            g_signal_connect(runtime.monitors[index], "changed", G_CALLBACK(directory_changed), NULL);
        g_object_unref(directory);
        free(directories[index]);
    }
    if (runtime.settings.track_stats)
        mute_stats_start(mute_day_today());
}

static void runtime_stop(void)
{
    for (int index = 0; index < 2; index++)
        if (runtime.monitors[index]) {
            g_file_monitor_cancel(runtime.monitors[index]);
            g_clear_object(&runtime.monitors[index]);
        }
    if (runtime.reload_id)
        g_source_remove(runtime.reload_id);
    runtime.reload_id = 0;
    mute_matcher_free(runtime.matcher);
    mute_wordlists_free(runtime.lists);
    mute_settings_free(&runtime.settings);
    mute_text_free(&runtime.scratch);
    g_ptr_array_free(runtime.engines, TRUE);
    runtime.matcher = NULL;
    runtime.lists = NULL;
    runtime.engines = NULL;
}

static void runtime_pause(void)
{
    mute_cooldown_cancel(&runtime.cooldown);
    mute_modal_hide();
    int minutes = runtime.settings.pause_minutes;
    runtime.settings.paused_until = mute_wall_clock() + minutes * 60.0;
    /* The emergency shortcut must work even with a full or read-only disk. */
    mute_settings_save(&runtime.settings);
    gchar *message = g_strdup_printf("Filter paused for %d %s.", minutes, minutes == 1 ? "minute" : "minutes");
    for (guint index = 0; index < runtime.engines->len; index++) {
        MuteEngine *engine = g_ptr_array_index(runtime.engines, index);
        engine_forget(engine);
        ibus_engine_update_auxiliary_text(IBUS_ENGINE(engine), ibus_text_new_from_string(message), TRUE);
    }
    g_free(message);
}

static void popup_closed(GPid pid, gint status, gpointer data)
{
    (void)status;
    (void)data;
    g_spawn_close_pid(pid);
    runtime.popup_pid = 0;
}

static void runtime_intervene(int seconds)
{
    /* Counting is optional; a full disk must not weaken the reaction. */
    if (runtime.settings.track_stats)
        mute_stats_record(mute_day_today());
    if (!runtime.popup || mute_modal_show(seconds) || runtime.popup_pid)
        return;
    /* Without the Shell extension, a window of the settings program shows the cooldown. */
    gchar *self = g_file_read_link("/proc/self/exe", NULL);
    if (!self)
        return;
    gchar *directory = g_path_get_dirname(self);
    gchar *program = g_build_filename(directory, MUTE_POPUP_PROGRAM, NULL);
    gchar duration[16];
    g_snprintf(duration, sizeof(duration), "%d", seconds);
    gchar *arguments[] = {program, (gchar *)"--intervention", duration, NULL};
    GPid pid = 0;
    /* The auxiliary text still works when no window can be shown. */
    if (g_spawn_async(NULL, arguments, NULL,
                      G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                      NULL, NULL, &pid, NULL)) {
        runtime.popup_pid = pid;
        g_child_watch_add(pid, popup_closed, NULL);
    }
    g_free(program);
    g_free(directory);
    g_free(self);
}

/* ---- one engine: one language in one input context ---- */

static void engine_reset_compose(MuteEngine *self) { mute_composer_reset(self->composer); }

static void engine_cancel_erase(MuteEngine *self)
{
    g_clear_pointer(&self->erase_expected, free);
    if (self->erase_timer) {
        g_source_remove(self->erase_timer);
        self->erase_timer = 0;
    }
}

/* Drop everything known about the field: the word, Compose state, a pending erase. */
static void engine_forget(MuteEngine *self)
{
    mute_composition_clear(&self->composition);
    engine_cancel_erase(self);
    engine_reset_compose(self);
}

static void engine_watch_surrounding(MuteEngine *self)
{
    /* Ask the application to report the text around the cursor. It is used
       for one comparison when a word is blocked, and never kept or logged. */
    if (runtime.settings.erase_blocked && !self->confidential && (self->capabilities & IBUS_CAP_SURROUNDING_TEXT))
        ibus_engine_get_surrounding_text(IBUS_ENGINE(self), NULL, NULL, NULL);
}

/* Delete the expected word if the field ends with it; otherwise look again. */
static gboolean engine_erase_if_confirmed(gpointer data)
{
    MuteEngine *self = data;
    self->erase_timer = 0;
    if (!self->erase_expected)
        return G_SOURCE_REMOVE;
    IBusText *surrounding = NULL;
    guint cursor = 0, anchor = 0;
    /* Reading also asks the application for a fresh report. */
    ibus_engine_get_surrounding_text(IBUS_ENGINE(self), &surrounding, &cursor, &anchor);
    const gchar *content = surrounding ? ibus_text_get_text(surrounding) : NULL;
    gsize length = self->erase_length;
    gboolean confirmed = FALSE;
    if (content && cursor == anchor && length <= cursor && mute_utf8_valid(content, strlen(content))) {
        mute_utf8_decode(content, strlen(content), &runtime.scratch);
        confirmed = cursor <= runtime.scratch.length
                    && !memcmp(runtime.scratch.data + cursor - length, self->erase_expected, length * sizeof(mute_char));
        /* The copy of the field has served its one comparison. */
        memset(runtime.scratch.data, 0, runtime.scratch.length * sizeof(mute_char));
        mute_text_clear(&runtime.scratch);
    }
    if (surrounding)
        g_object_unref(surrounding);
    if (confirmed) {
        g_clear_pointer(&self->erase_expected, free);
        ibus_engine_delete_surrounding_text(IBUS_ENGINE(self), -(gint)length, (guint)length);
    } else if (self->erase_attempt < G_N_ELEMENTS(ERASE_RECHECK_MS)) {
        self->erase_timer = g_timeout_add(ERASE_RECHECK_MS[self->erase_attempt++], engine_erase_if_confirmed, self);
    } else {
        g_clear_pointer(&self->erase_expected, free);
    }
    return G_SOURCE_REMOVE;
}

/* Remove the blocked word where the application confirms it is there. The
   last `swallowed` characters of the tracked run belong to the key being
   withheld and never reached the application. */
static void engine_erase(MuteEngine *self, gsize swallowed)
{
    engine_cancel_erase(self);
    if (!runtime.settings.erase_blocked || !(self->capabilities & IBUS_CAP_SURROUNDING_TEXT))
        return;
    const mute_text *text = &self->composition.text;
    gsize offending = mute_matcher_offending_length(runtime.matcher, text->data, text->length);
    if (offending <= swallowed)
        return;
    gsize count = offending - swallowed, end = text->length - swallowed;
    self->erase_expected = mute_alloc(count * sizeof(mute_char));
    memcpy(self->erase_expected, text->data + end - count, count * sizeof(mute_char));
    self->erase_length = count;
    self->erase_attempt = 0;
    engine_erase_if_confirmed(self);
}

/* Show the remaining cooldown; false once it is over. */
static gboolean engine_feedback(MuteEngine *self)
{
    double remaining = mute_cooldown_remaining(&runtime.cooldown, mute_monotonic());
    long count = (long)ceil(remaining);
    gchar *message = g_strdup_printf("Watch your language. Try again in %ld %s.", count, count == 1 ? "second" : "seconds");
    ibus_engine_update_auxiliary_text(IBUS_ENGINE(self), ibus_text_new_from_string(message), remaining > 0);
    g_free(message);
    return remaining > 0;
}

static gboolean engine_tick(gpointer data)
{
    MuteEngine *self = data;
    if (engine_feedback(self))
        return G_SOURCE_CONTINUE;
    self->tick_id = 0;
    return G_SOURCE_REMOVE;
}

/* Judge the tracked word at its end. True when it was blocked. Safe text has
   already reached the application through its original key events;
   re-committing it would replace autocomplete and selection. */
static gboolean engine_finish(MuteEngine *self, gsize swallowed, gboolean erase)
{
    const mute_text *text = &self->composition.text;
    if (!text->length || !mute_matcher_detect(runtime.matcher, text->data, text->length)) {
        mute_composition_clear(&self->composition);
        return FALSE;
    }
    int seconds = mute_cooldown_hit(&runtime.cooldown, &runtime.settings, mute_monotonic());
    if (erase)
        engine_erase(self, swallowed);
    mute_composition_clear(&self->composition);
    runtime_intervene(seconds);
    engine_feedback(self);
    if (!self->tick_id)
        self->tick_id = g_timeout_add_seconds(1, engine_tick, self);
    return TRUE;
}

/* React at once, but only to a word no further letter could make innocent. */
static gboolean engine_after_edit(MuteEngine *self, gsize swallowed, gboolean erase)
{
    const mute_text *text = &self->composition.text;
    if (runtime.settings.instant_trigger && mute_matcher_typing(runtime.matcher, text->data, text->length))
        return engine_finish(self, swallowed, erase);
    return FALSE;
}

static gboolean is_modifier_key(guint keyval)
{
    switch (keyval) {
    case IBUS_KEY_Shift_L: case IBUS_KEY_Shift_R: case IBUS_KEY_Control_L: case IBUS_KEY_Control_R:
    case IBUS_KEY_Alt_L: case IBUS_KEY_Alt_R: case IBUS_KEY_Super_L: case IBUS_KEY_Super_R:
    case IBUS_KEY_Meta_L: case IBUS_KEY_Meta_R: case IBUS_KEY_Caps_Lock: case IBUS_KEY_Num_Lock:
    case IBUS_KEY_ISO_Level3_Shift:
        return TRUE;
    default:
        return FALSE;
    }
}

static gboolean is_submit_key(guint keyval) { return keyval == IBUS_KEY_Return || keyval == IBUS_KEY_KP_Enter; }

static void engine_commit(MuteEngine *self, const mute_char *text, gsize length)
{
    char *utf8 = mute_utf8_string(text, length);
    ibus_engine_commit_text(IBUS_ENGINE(self), ibus_text_new_from_string(utf8));
    free(utf8);
}

static gboolean mute_engine_process_key_event(IBusEngine *engine, guint keyval, guint keycode, guint state)
{
    (void)keycode;
    MuteEngine *self = (MuteEngine *)engine;
    if (state & IBUS_RELEASE_MASK)
        return FALSE;
    const guint emergency = IBUS_CONTROL_MASK | IBUS_SHIFT_MASK;
    if (keyval == IBUS_KEY_F12 && (state & emergency) == emergency) {
        runtime_pause();
        return TRUE;
    }
    if (self->confidential)
        return FALSE;
    if (!runtime_active()) {
        engine_reset_compose(self);
        mute_composition_clear(&self->composition);
        return FALSE;
    }
    if (is_modifier_key(keyval))
        return FALSE;
    gboolean shortcut = (state & SHORTCUT_MASK) != 0;
    if (mute_cooldown_remaining(&runtime.cooldown, mute_monotonic()) > 0) {
        engine_feedback(self);
        /* Permit window management, navigation, editing and clipboard shortcuts.
           Text and submit keys remain blocked in this input method. */
        if (shortcut && !is_submit_key(keyval))
            return FALSE;
        return ibus_keyval_to_unicode(keyval) || is_submit_key(keyval) || keyval == IBUS_KEY_Tab;
    }
    if (shortcut) {
        engine_reset_compose(self);
        if (is_submit_key(keyval))
            return engine_finish(self, 0, TRUE);
        mute_composition_clear(&self->composition);
        return FALSE;
    }

    /* The characters this key stands for: one for an ordinary key, possibly
       several for a completed Compose sequence. */
    mute_char single[1];
    mute_text sequence = {0};
    const mute_char *typed = NULL;
    gsize typed_length = 0;
    gboolean composed = FALSE;
    if (mute_is_compose_start(keyval) || mute_composer_composing(self->composer)) {
        if (self->composer && (keyval == IBUS_KEY_Escape || keyval == IBUS_KEY_BackSpace)) {
            engine_reset_compose(self);
            return TRUE;
        }
        if (!self->composer)
            self->composer = mute_composer_new();
        char completed[MUTE_COMPOSE_MAX_UTF8];
        mute_compose_status status = self->composer ? mute_composer_feed(self->composer, keyval, completed)
                                                    : MUTE_COMPOSE_FAILED;
        if (status == MUTE_COMPOSE_FAILED) {
            ibus_engine_update_auxiliary_text(
                engine, ibus_text_new_from_string("Compose needs the system library libxkbcommon."), TRUE);
            return TRUE;
        }
        if (status == MUTE_COMPOSE_COMPOSING)
            return TRUE;
        if (status == MUTE_COMPOSE_COMPOSED) {
            mute_utf8_decode(completed, strlen(completed), &sequence);
            typed = sequence.data;
            typed_length = sequence.length;
            composed = TRUE;
            engine_reset_compose(self);
        } else if (status == MUTE_COMPOSE_CANCELLED) {
            engine_reset_compose(self);
        } else if (mute_is_compose_start(keyval)) {
            return TRUE;
        }
    }

    gboolean handled = FALSE;
    if (keyval == IBUS_KEY_Escape) {
        mute_composition_clear(&self->composition);
    } else if (keyval == IBUS_KEY_BackSpace && self->composition.text.length) {
        mute_composition_backspace(&self->composition);
        /* This Backspace still reaches the application, so its text is
           about to change: leave it alone instead of erasing a stale tail. */
        engine_after_edit(self, 0, FALSE);
    } else if (keyval == IBUS_KEY_Delete || keyval == IBUS_KEY_Left || keyval == IBUS_KEY_Right
               || keyval == IBUS_KEY_Home || keyval == IBUS_KEY_End) {
        mute_composition_clear(&self->composition);
    } else {
        if (!composed) {
            single[0] = ibus_keyval_to_unicode(keyval);
            typed = single;
            typed_length = single[0] ? 1 : 0;
        }
        gboolean spaces = typed_length > 0, word = typed_length > 0;
        for (gsize index = 0; index < typed_length; index++) {
            unsigned category = mute_category(typed[index]);
            gboolean space = mute_isspace(typed[index]);
            spaces = spaces && space;
            word = word && !space && category != MUTE_CC && category != MUTE_CS && category != MUTE_CN;
        }
        if (composed && spaces) {
            if (!engine_finish(self, 0, TRUE))
                engine_commit(self, typed, typed_length);
            handled = TRUE;
        } else if (word) {
            /* Validate a full buffer before any part can reach the client. */
            if (!mute_composition_insert(&self->composition, typed, typed_length)) {
                handled = engine_finish(self, 0, TRUE);
                if (!handled)
                    mute_composition_insert(&self->composition, typed, typed_length);
            }
            if (!handled) {
                if (engine_after_edit(self, typed_length, TRUE)) {
                    handled = TRUE;
                } else if (composed) {
                    engine_commit(self, typed, typed_length);
                    handled = TRUE;
                }
            }
        } else {
            /* A boundary: validate the tracked word without generating commits or preedit. */
            handled = engine_finish(self, 0, TRUE);
        }
    }
    mute_text_free(&sequence);
    return handled;
}

static gboolean is_confidential(guint purpose, guint hints)
{
    return (purpose != IBUS_INPUT_PURPOSE_FREE_FORM && purpose != IBUS_INPUT_PURPOSE_ALPHA)
           || (hints & IBUS_INPUT_HINT_PRIVATE) != 0;
}

static void mute_engine_set_content_type(IBusEngine *engine, guint purpose, guint hints)
{
    MuteEngine *self = (MuteEngine *)engine;
    self->confidential = is_confidential(purpose, hints);
    engine_forget(self);
    engine_watch_surrounding(self);
}

static void mute_engine_set_capabilities(IBusEngine *engine, guint capabilities)
{
    MuteEngine *self = (MuteEngine *)engine;
    self->capabilities = capabilities;
    engine_watch_surrounding(self);
}

static void mute_engine_focus_in(IBusEngine *engine)
{
    MuteEngine *self = (MuteEngine *)engine;
    engine_forget(self);
    guint purpose = 0, hints = 0;
    ibus_engine_get_content_type(engine, &purpose, &hints);
    self->confidential = is_confidential(purpose, hints);
    engine_watch_surrounding(self);
    if (!self->confidential && mute_cooldown_remaining(&runtime.cooldown, mute_monotonic()) > 0)
        engine_feedback(self);
}

static void mute_engine_focus_out(IBusEngine *engine)
{
    /* Never commit, delete or penalize text while focus is moving. The
       native application owns its contents, selection and autocomplete. */
    MuteEngine *self = (MuteEngine *)engine;
    engine_forget(self);
    self->confidential = FALSE;
}

static void mute_engine_reset(IBusEngine *engine)
{
    /* A reset follows this engine's own deletion request in some clients;
       it must not cancel the wait for that same request's confirmation. */
    MuteEngine *self = (MuteEngine *)engine;
    mute_composition_clear(&self->composition);
    engine_reset_compose(self);
}

static void mute_engine_disable(IBusEngine *engine) { engine_forget((MuteEngine *)engine); }

static void mute_engine_destroy(IBusObject *object)
{
    MuteEngine *self = (MuteEngine *)object;
    if (self->tick_id) {
        g_source_remove(self->tick_id);
        self->tick_id = 0;
    }
    engine_cancel_erase(self);
    if (runtime.engines)
        g_ptr_array_remove(runtime.engines, self);
    mute_composition_free(&self->composition);
    g_clear_pointer(&self->composer, mute_composer_free);
    IBUS_OBJECT_CLASS(mute_engine_parent_class)->destroy(object);
}

static void mute_engine_init(MuteEngine *self)
{
    self->serial = ++runtime.serial;
    g_ptr_array_add(runtime.engines, self);
}

static void mute_engine_class_init(MuteEngineClass *klass)
{
    IBusEngineClass *engine_class = IBUS_ENGINE_CLASS(klass);
    engine_class->process_key_event = mute_engine_process_key_event;
    engine_class->set_content_type = mute_engine_set_content_type;
    engine_class->set_capabilities = mute_engine_set_capabilities;
    engine_class->focus_in = mute_engine_focus_in;
    engine_class->focus_out = mute_engine_focus_out;
    engine_class->reset = mute_engine_reset;
    engine_class->disable = mute_engine_disable;
    IBUS_OBJECT_CLASS(klass)->destroy = mute_engine_destroy;
}

/* ---- the process ---- */

static gboolean quit_loop(gpointer loop)
{
    g_main_loop_quit(loop);
    return G_SOURCE_REMOVE;
}

static void bus_disconnected(IBusBus *bus, gpointer loop)
{
    (void)bus;
    g_main_loop_quit(loop);
}

/* Serve both engines until IBus goes away or the process is told to stop.
   `ready` runs once the input method is registered. */
static int engine_run(gboolean popup, void (*ready)(GMainLoop *loop))
{
    /* Only the character type: it names the Compose table. Numbers in the
       settings file keep the C format. */
    setlocale(LC_CTYPE, "");
    ibus_init();
    IBusBus *bus = ibus_bus_new();
    if (!ibus_bus_is_connected(bus)) {
        fprintf(stderr, "IBus is not available. Run Mute inside a GNOME session; `profanity doctor` explains what is missing.\n");
        g_object_unref(bus);
        return 1;
    }
    runtime_start(popup);
    IBusFactory *factory = ibus_factory_new(ibus_bus_get_connection(bus));
    for (gsize index = 0; index < G_N_ELEMENTS(ENGINE_NAMES); index++)
        ibus_factory_add_engine(factory, ENGINE_NAMES[index], mute_engine_get_type());
    GMainLoop *loop = g_main_loop_new(NULL, FALSE);
    g_signal_connect(bus, "disconnected", G_CALLBACK(bus_disconnected), loop);
    int status = 0;
    if (!ibus_bus_request_name(bus, MUTE_ENGINE_BUS_NAME, 0)) {
        fprintf(stderr, "The input method could not be registered with IBus.\n");
        status = 1;
    } else {
        g_unix_signal_add(SIGINT, quit_loop, loop);
        g_unix_signal_add(SIGTERM, quit_loop, loop);
        if (ready)
            ready(loop);
        g_main_loop_run(loop);
    }
    while (runtime.engines->len)
        ibus_object_destroy(IBUS_OBJECT(g_ptr_array_index(runtime.engines, runtime.engines->len - 1)));
    ibus_object_destroy(IBUS_OBJECT(factory));
    g_object_unref(factory);
    g_main_loop_unref(loop);
    g_object_unref(bus);
    runtime_stop();
    return status;
}

#ifndef MUTE_ENGINE_NO_MAIN
int main(void) { return engine_run(TRUE, NULL); }
#endif
