#define _POSIX_C_SOURCE 200809L

#include "desktop.h"

#include <ibus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "install.h"
#include "modal.h"

#define SOURCES_SCHEMA "org.gnome.desktop.input-sources"

static const char *const MUTE_SOURCES[2][2] = {{"ibus", "mute-en"}, {"ibus", "mute-ru"}};
static const char *const NATIVE_SOURCES[2][2] = {{"xkb", "us"}, {"xkb", "ru"}};
enum { QUERY_TIMEOUT_MS = 750, RESTART_TIMEOUT_MS = 10000, RECONNECT_MS = 6000 };

/* ---- GNOME's list of input sources ---- */

static bool is_pair(const char *type, const char *name, const char *const pair[2])
{
    return !strcmp(type, pair[0]) && !strcmp(name, pair[1]);
}

static bool listed(GPtrArray *seen, const char *type, const char *name)
{
    for (guint index = 0; index + 1 < seen->len; index += 2)
        if (!strcmp(g_ptr_array_index(seen, index), type) && !strcmp(g_ptr_array_index(seen, index + 1), name))
            return true;
    return false;
}

GVariant *mute_desktop_map_sources(GVariant *sources, gboolean enable, gboolean ensure)
{
    const char *const (*from)[2] = enable ? NATIVE_SOURCES : MUTE_SOURCES;
    const char *const (*to)[2] = enable ? MUTE_SOURCES : NATIVE_SOURCES;
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a(ss)"));
    GPtrArray *seen = g_ptr_array_new();
    GVariantIter iter;
    const gchar *type, *name;
    g_variant_iter_init(&iter, sources);
    while (g_variant_iter_next(&iter, "(&s&s)", &type, &name)) {
        for (int index = 0; index < 2; index++)
            if (is_pair(type, name, from[index])) {
                type = to[index][0];
                name = to[index][1];
                break;
            }
        if (listed(seen, type, name))
            continue;
        g_variant_builder_add(&builder, "(ss)", type, name);
        g_ptr_array_add(seen, (gpointer)type);
        g_ptr_array_add(seen, (gpointer)name);
    }
    for (int index = 0; ensure && index < 2; index++)
        if (!listed(seen, MUTE_SOURCES[index][0], MUTE_SOURCES[index][1]))
            g_variant_builder_add(&builder, "(ss)", MUTE_SOURCES[index][0], MUTE_SOURCES[index][1]);
    g_ptr_array_free(seen, TRUE);
    return g_variant_builder_end(&builder);
}

/* NULL where GNOME's input-source settings do not exist, instead of the
   abort that asking for a missing schema causes. */
static GSettings *settings_for(const char *schema_id)
{
    GSettingsSchemaSource *source = g_settings_schema_source_get_default();
    GSettingsSchema *schema = source ? g_settings_schema_source_lookup(source, schema_id, TRUE) : NULL;
    if (!schema)
        return NULL;
    g_settings_schema_unref(schema);
    return g_settings_new(schema_id);
}

static bool update_sources(gboolean enable, GError **error)
{
    GSettings *settings = settings_for(SOURCES_SCHEMA);
    if (!settings) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "GNOME input-source settings are not available here.");
        return false;
    }
    static const char *const keys[] = {"mru-sources", "sources"};
    /* Keep source references and their recent order together, or leave both
       untouched when GNOME disallows one of the changes. */
    g_settings_delay(settings);
    bool written = true;
    for (int index = 0; written && index < 2; index++) {
        GVariant *current = g_settings_get_value(settings, keys[index]);
        GVariant *mapped = mute_desktop_map_sources(current, enable, enable && index == 1);
        written = g_settings_set_value(settings, keys[index], mapped);
        g_variant_unref(current);
    }
    if (written) {
        g_settings_apply(settings);
    } else {
        g_settings_revert(settings);
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                            "GNOME did not allow input-source changes. The previous settings were preserved.");
    }
    g_object_unref(settings);
    g_settings_sync();
    return written;
}

bool mute_desktop_restore_sources(GError **error)
{
    /* Where GNOME's settings do not exist there is nothing to put back. */
    GSettings *settings = settings_for(SOURCES_SCHEMA);
    if (!settings)
        return true;
    g_object_unref(settings);
    return update_sources(FALSE, error);
}

static char *describe_sources(GVariant *sources)
{
    GString *text = g_string_new("[");
    GVariantIter iter;
    const gchar *type, *name;
    g_variant_iter_init(&iter, sources);
    while (g_variant_iter_next(&iter, "(&s&s)", &type, &name))
        g_string_append_printf(text, "%s('%s', '%s')", text->len > 1 ? ", " : "", type, name);
    g_string_append_c(text, ']');
    return g_string_free(text, FALSE);
}

/* ---- questions to IBus, each bounded in time ---- */

typedef struct {
    gboolean done, failed;
    GList *engines;
    IBusEngineDesc *engine;
} bus_answer;

static void wait_for(gboolean *done, guint timeout_ms)
{
    GMainContext *context = g_main_context_default();
    gint64 deadline = g_get_monotonic_time() + (gint64)timeout_ms * 1000;
    while (!*done && g_get_monotonic_time() < deadline) {
        if (g_main_context_pending(context))
            g_main_context_iteration(context, FALSE);
        else
            g_usleep(10000);
    }
}

static void engines_listed(GObject *source, GAsyncResult *result, gpointer data)
{
    bus_answer *answer = data;
    GError *error = NULL;
    answer->engines = ibus_bus_list_engines_async_finish(IBUS_BUS(source), result, &error);
    answer->failed = error != NULL;
    g_clear_error(&error);
    answer->done = TRUE;
}

static void engine_reported(GObject *source, GAsyncResult *result, gpointer data)
{
    bus_answer *answer = data;
    GError *error = NULL;
    answer->engine = ibus_bus_get_global_engine_async_finish(IBUS_BUS(source), result, &error);
    answer->failed = error != NULL;
    g_clear_error(&error);
    answer->done = TRUE;
}

/* Whether IBus knows both Mute engines; false also when it did not answer. */
static bool engines_registered(IBusBus *bus, bool *answered)
{
    /* The answer outlives this call if IBus replies late, so it is not on the stack. */
    bus_answer *answer = g_new0(bus_answer, 1);
    GCancellable *cancellable = g_cancellable_new();
    ibus_bus_list_engines_async(bus, QUERY_TIMEOUT_MS, cancellable, engines_listed, answer);
    wait_for(&answer->done, QUERY_TIMEOUT_MS + 100);
    bool found[2] = {false, false};
    if (answer->done && !answer->failed)
        for (GList *item = answer->engines; item; item = item->next) {
            const gchar *name = ibus_engine_desc_get_name(item->data);
            for (int index = 0; index < 2; index++)
                found[index] = found[index] || !strcmp(name, MUTE_SOURCES[index][1]);
        }
    if (answered)
        *answered = answer->done && !answer->failed;
    if (answer->done) {
        g_list_free_full(answer->engines, g_object_unref);
        g_free(answer);
    } else {
        /* Leaked on purpose: a late reply would otherwise write into freed memory. */
        g_cancellable_cancel(cancellable);
    }
    g_object_unref(cancellable);
    return found[0] && found[1];
}

static bool bus_registered(IBusBus *bus)
{
    return ibus_bus_is_connected(bus) && engines_registered(bus, NULL);
}

static void restart_finished(GObject *source, GAsyncResult *result, gpointer data)
{
    g_subprocess_wait_finish(G_SUBPROCESS(source), result, NULL);
    *(gboolean *)data = TRUE;
}

/* A bus on which both Mute engines are known, loading them if necessary. */
static IBusBus *ready_bus(GError **error)
{
    ibus_init();
    IBusBus *bus = ibus_bus_new();
    if (bus_registered(bus))
        return bus;
    mute_install_paths paths;
    mute_install_paths_get(&paths);
    bool installed = g_file_test(paths.component, G_FILE_TEST_IS_REGULAR) && g_file_test(paths.dropin, G_FILE_TEST_IS_REGULAR);
    mute_install_paths_clear(&paths);
    if (!installed) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                            "Mute is not installed for this user. Run profanity install, then enable the filter.");
        g_object_unref(bus);
        return NULL;
    }
    GSubprocess *restart = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL,
                                            "systemctl", "--user", "restart", MUTE_IBUS_SERVICE, NULL);
    static gboolean finished;
    finished = FALSE;
    if (restart) {
        g_subprocess_wait_async(restart, NULL, restart_finished, &finished);
        wait_for(&finished, RESTART_TIMEOUT_MS);
    }
    if (!restart || !finished) {
        if (restart) {
            g_subprocess_force_exit(restart);
            wait_for(&finished, 2000);
            g_object_unref(restart);
        }
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT,
                            "Could not load the Mute input methods: IBus did not restart in time. "
                            "Try enabling the filter from your GNOME session, or run profanity doctor.");
        g_object_unref(bus);
        return NULL;
    }
    gboolean restarted = g_subprocess_get_successful(restart);
    g_object_unref(restart);
    if (!restarted) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "Could not restart IBus. Enable the filter from your GNOME session, "
                            "or run profanity doctor for diagnostics. Input sources were not changed.");
        g_object_unref(bus);
        return NULL;
    }
    /* The bus object watches for the new daemon; its reconnection needs the main context to run. */
    gint64 deadline = g_get_monotonic_time() + (gint64)RECONNECT_MS * 1000;
    while (g_get_monotonic_time() < deadline) {
        while (g_main_context_pending(NULL) && g_get_monotonic_time() < deadline)
            g_main_context_iteration(NULL, FALSE);
        if (bus_registered(bus))
            return bus;
        g_usleep(50000);
    }
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                        "IBus restarted, but the Mute input methods are missing. Run profanity install and enable "
                        "the filter again; profanity doctor shows diagnostics. Input sources were not changed.");
    g_object_unref(bus);
    return NULL;
}

/* ---- status ---- */

void mute_desktop_status_clear(mute_desktop_status *status)
{
    g_free(status->sources);
    g_free(status->global_engine);
    memset(status, 0, sizeof(*status));
}

const char *mute_desktop_code_name(mute_desktop_code code)
{
    static const char *const names[] = {"unavailable", "requires_load", "requires_setup", "ordinary_source", "source_active"};
    return names[code];
}

const char *mute_desktop_message(const mute_desktop_status *status, mute_language language)
{
    if (language == MUTE_LANGUAGE_RU)
        return status->message_ru;
    switch (status->code) {
    case MUTE_DESKTOP_SOURCE_ACTIVE:
        return "The selected Mute source filters typing in applications that support IBus.";
    case MUTE_DESKTOP_REQUIRES_LOAD:
        return "Mute input methods are not loaded. Enable the filter to load them.";
    case MUTE_DESKTOP_REQUIRES_SETUP:
        return "The filter is not connected; ordinary input sources are configured.";
    case MUTE_DESKTOP_ORDINARY_SOURCE:
        return "The selected input source bypasses Mute. Select Mute EN/RU with Super+Space.";
    default:
        return "GNOME input sources or IBus are unavailable. Enable the filter in your GNOME session.";
    }
}

void mute_desktop_inspect(mute_desktop_status *status)
{
    memset(status, 0, sizeof(*status));
    status->code = MUTE_DESKTOP_UNAVAILABLE;
    GSettings *settings = settings_for(SOURCES_SCHEMA);
    if (!settings) {
        status->message_ru = "Настройки источников ввода GNOME недоступны.";
        return;
    }
    GVariant *sources = g_settings_get_value(settings, "sources");
    status->sources = describe_sources(sources);
    bool configured = false;
    GVariantIter iter;
    const gchar *type, *name;
    g_variant_iter_init(&iter, sources);
    while (g_variant_iter_next(&iter, "(&s&s)", &type, &name))
        configured = configured || is_pair(type, name, MUTE_SOURCES[0]) || is_pair(type, name, MUTE_SOURCES[1]);
    g_variant_unref(sources);
    g_object_unref(settings);

    ibus_init();
    IBusBus *bus = ibus_bus_new();
    if (!ibus_bus_is_connected(bus)) {
        status->message_ru = "IBus недоступен. Подключите фильтр в своём сеансе GNOME.";
        g_object_unref(bus);
        return;
    }
    bool answered = false;
    bool registered = engines_registered(bus, &answered);
    if (!answered) {
        status->message_ru = "Состояние IBus недоступно; подключите фильтр повторно.";
        g_object_unref(bus);
        return;
    }
    bus_answer *answer = g_new0(bus_answer, 1);
    GCancellable *cancellable = g_cancellable_new();
    ibus_bus_get_global_engine_async(bus, QUERY_TIMEOUT_MS, cancellable, engine_reported, answer);
    wait_for(&answer->done, QUERY_TIMEOUT_MS + 100);
    if (answer->done && !answer->failed && answer->engine)
        status->global_engine = g_strdup(ibus_engine_desc_get_name(answer->engine));
    bool asked = answer->done && !answer->failed;
    if (answer->done) {
        g_clear_object(&answer->engine);
        g_free(answer);
    } else {
        g_cancellable_cancel(cancellable);
    }
    g_object_unref(cancellable);
    /* A freshly started daemon can have a registry before GNOME selects any
       engine. It still needs setup or loading, not a repair of the bus. */
    if (!asked && !ibus_bus_is_connected(bus)) {
        status->message_ru = "IBus отключён; подключите фильтр повторно.";
        g_object_unref(bus);
        return;
    }
    g_object_unref(bus);

    status->engines_ready = registered;
    bool selected = status->global_engine && (!strcmp(status->global_engine, MUTE_SOURCES[0][1])
                                              || !strcmp(status->global_engine, MUTE_SOURCES[1][1]));
    if (!registered) {
        status->code = MUTE_DESKTOP_REQUIRES_LOAD;
        status->message_ru = "Методы Тише ещё не загружены. Подключите фильтр: IBus будет перезапущен автоматически.";
    } else if (!configured) {
        status->code = MUTE_DESKTOP_REQUIRES_SETUP;
        status->message_ru = "Фильтр ещё не подключён: сейчас настроены обычные источники ввода.";
    } else if (!selected) {
        status->code = MUTE_DESKTOP_ORDINARY_SOURCE;
        status->message_ru = "Сейчас выбран источник, который обходит Тише. Выберите Тише EN/RU через Super+Space.";
    } else {
        status->code = MUTE_DESKTOP_SOURCE_ACTIVE;
        status->message_ru = "Выбран источник Тише: ввод проходит через фильтр в приложениях с IBus.";
    }
}

/* ---- on and off ---- */

int mute_desktop_enable(void)
{
    GError *error = NULL;
    IBusBus *bus = ready_bus(&error);
    if (bus) {
        g_object_unref(bus);
        update_sources(TRUE, &error);
    }
    if (error) {
        fprintf(stderr, "%s\n", error->message);
        g_error_free(error);
        return 1;
    }
    bool modal_ready = mute_modal_request_enable();
    puts("Russian and English now use Mute. Their order and other keyboard layouts were preserved.");
    puts("Super+Space switches languages. Ctrl+Shift+F12 pauses the filter.");
    if (!modal_ready)
        puts("Full desktop cooldown: sign out and back in once to load the GNOME extension.");
    return 0;
}

int mute_desktop_disable(void)
{
    GError *error = NULL;
    if (!update_sources(FALSE, &error)) {
        fprintf(stderr, "%s\n", error->message);
        g_error_free(error);
        return 1;
    }
    puts("Mute input sources were replaced with ordinary US/RU layouts. Their order and other layouts were preserved.");
    return 0;
}
