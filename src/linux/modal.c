#include "modal.h"

#include <gio/gio.h>
#include <math.h>
#include <string.h>

static GVariant *call(const char *interface, const char *method, GVariant *parameters, const char *result_type)
{
    GDBusConnection *connection = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (!connection) {
        if (parameters)
            g_variant_unref(g_variant_ref_sink(parameters));
        return NULL;
    }
    /* Never start the Shell: only an already running one can answer. */
    GVariant *result = g_dbus_connection_call_sync(connection, MUTE_MODAL_BUS_NAME, MUTE_MODAL_OBJECT_PATH, interface,
                                                   method, parameters, G_VARIANT_TYPE(result_type),
                                                   G_DBUS_CALL_FLAGS_NO_AUTO_START, MUTE_MODAL_TIMEOUT_MS, NULL, NULL);
    g_object_unref(connection);
    return result;
}

bool mute_modal_show(double seconds)
{
    if (!isfinite(seconds))
        return false;
    double whole = ceil(seconds);
    guint32 duration = whole < 1 ? 1 : whole > 60 ? 60 : (guint32)whole;
    GVariant *result = call(MUTE_MODAL_INTERFACE, "Show", g_variant_new("(u)", duration), "(b)");
    if (!result)
        return false;
    gboolean shown = FALSE;
    g_variant_get(result, "(b)", &shown);
    g_variant_unref(result);
    return shown;
}

bool mute_modal_hide(void)
{
    GVariant *result = call(MUTE_MODAL_INTERFACE, "Hide", NULL, "()");
    if (!result)
        return false;
    g_variant_unref(result);
    return true;
}

bool mute_modal_available(void)
{
    GVariant *result = call("org.freedesktop.DBus.Introspectable", "Introspect", NULL, "(s)");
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
