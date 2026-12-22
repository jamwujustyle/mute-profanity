#include "modal.h"

#include <gio/gio.h>
#include <math.h>
#include <string.h>

/* `unknown`, when given, tells whether the Shell answered that it has no such method. */
static GVariant *call(const char *interface, const char *method, GVariant *parameters, const char *result_type,
                      bool *unknown)
{
    if (unknown)
        *unknown = false;
    GDBusConnection *connection = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (!connection) {
        if (parameters)
            g_variant_unref(g_variant_ref_sink(parameters));
        return NULL;
    }
    /* Never start the Shell: only an already running one can answer. */
    GError *error = NULL;
    GVariant *result = g_dbus_connection_call_sync(connection, MUTE_MODAL_BUS_NAME, MUTE_MODAL_OBJECT_PATH, interface,
                                                   method, parameters, G_VARIANT_TYPE(result_type),
                                                   G_DBUS_CALL_FLAGS_NO_AUTO_START, MUTE_MODAL_TIMEOUT_MS, NULL, &error);
    if (unknown && error)
        *unknown = g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD);
    g_clear_error(&error);
    g_object_unref(connection);
    return result;
}

static guint32 as_count(unsigned long value)
{
    return value > 1000000000ul ? 1000000000u : (guint32)value;
}

bool mute_modal_show(double seconds, const mute_modal_details *details)
{
    if (!isfinite(seconds))
        return false;
    double whole = ceil(seconds);
    guint32 duration = whole < 1 ? 1 : whole > 60 ? 60 : (guint32)whole;
    GVariant *result = NULL;
    bool unknown = details == NULL;
    if (details) {
        GVariantBuilder values;
        g_variant_builder_init(&values, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&values, "{sv}", "strikes", g_variant_new_uint32(as_count(details->strikes)));
        g_variant_builder_add(&values, "{sv}", "base", g_variant_new_uint32(as_count(details->base_seconds)));
        g_variant_builder_add(&values, "{sv}", "counted", g_variant_new_uint32(details->counted ? 1 : 0));
        if (details->counted) {
            g_variant_builder_add(&values, "{sv}", "today", g_variant_new_uint32(as_count(details->today)));
            g_variant_builder_add(&values, "{sv}", "week", g_variant_new_uint32(as_count(details->week)));
            g_variant_builder_add(&values, "{sv}", "best", g_variant_new_uint32(as_count(details->best_clean_days)));
            g_variant_builder_add(&values, "{sv}", "total", g_variant_new_uint32(as_count(details->total)));
        }
        result = call(MUTE_MODAL_INTERFACE, "Present", g_variant_new("(ua{sv})", duration, &values), "(b)", &unknown);
    }
    /* A Shell that loaded the extension before it had the details keeps it until the next sign-in. */
    if (!result && unknown)
        result = call(MUTE_MODAL_INTERFACE, "Show", g_variant_new("(u)", duration), "(b)", NULL);
    if (!result)
        return false;
    gboolean shown = FALSE;
    g_variant_get(result, "(b)", &shown);
    g_variant_unref(result);
    return shown;
}

bool mute_modal_hide(void)
{
    GVariant *result = call(MUTE_MODAL_INTERFACE, "Hide", NULL, "()", NULL);
    if (!result)
        return false;
    g_variant_unref(result);
    return true;
}

bool mute_modal_available(void)
{
    GVariant *result = call("org.freedesktop.DBus.Introspectable", "Introspect", NULL, "(s)", NULL);
    if (!result)
        return false;
    const gchar *description = NULL;
    g_variant_get(result, "(&s)", &description);
    bool found = false;
    GDBusNodeInfo *node = description ? g_dbus_node_info_new_for_xml(description, NULL) : NULL;
    if (node) {
        found = g_dbus_node_info_lookup_interface(node, MUTE_MODAL_INTERFACE) != NULL;
        g_dbus_node_info_unref(node);
    }
    g_variant_unref(result);
    return found;
}

/* The Shell's settings, or NULL where there is no GNOME Shell: asking for a
   missing schema would abort the program. */
static GSettings *shell_settings(void)
{
    GSettingsSchemaSource *source = g_settings_schema_source_get_default();
    GSettingsSchema *schema = source ? g_settings_schema_source_lookup(source, "org.gnome.shell", TRUE) : NULL;
    if (!schema)
        return NULL;
    g_settings_schema_unref(schema);
    return g_settings_new("org.gnome.shell");
}

/* Write the list under `key` with the extension present or absent. */
static void list_extension(GSettings *settings, const char *key, bool present)
{
    gchar **current = g_settings_get_strv(settings, key);
    GPtrArray *updated = g_ptr_array_new();
    bool found = false;
    for (gchar **item = current; *item; item++) {
        bool ours = !strcmp(*item, MUTE_MODAL_UUID);
        found = found || ours;
        if (!ours || present)
            g_ptr_array_add(updated, *item);
    }
    if (present && !found)
        g_ptr_array_add(updated, (gpointer)MUTE_MODAL_UUID);
    g_ptr_array_add(updated, NULL);
    if (found != present)
        g_settings_set_strv(settings, key, (const gchar *const *)updated->pdata);
    g_ptr_array_free(updated, TRUE);
    g_strfreev(current);
}

bool mute_modal_request_enable(void)
{
    GSettings *settings = shell_settings();
    if (!settings)
        return false;
    list_extension(settings, "enabled-extensions", true);
    list_extension(settings, "disabled-extensions", false);
    g_object_unref(settings);
    g_settings_sync();
    /* This works when the Shell already knows the extension; a newly staged
       one stays pending until a new session. Unsafe Shell evaluation is never used. */
    GDBusConnection *connection = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (connection) {
        GVariant *result = g_dbus_connection_call_sync(connection, MUTE_MODAL_BUS_NAME, "/org/gnome/Shell",
                                                       "org.gnome.Shell.Extensions", "EnableExtension",
                                                       g_variant_new("(s)", MUTE_MODAL_UUID), G_VARIANT_TYPE("(b)"),
                                                       G_DBUS_CALL_FLAGS_NO_AUTO_START, MUTE_MODAL_TIMEOUT_MS, NULL, NULL);
        if (result)
            g_variant_unref(result);
        g_object_unref(connection);
    }
    return mute_modal_available();
}

void mute_modal_disable(void)
{
    mute_modal_hide();
    GSettings *settings = shell_settings();
    if (!settings)
        return;
    list_extension(settings, "enabled-extensions", false);
    g_object_unref(settings);
    g_settings_sync();
}
