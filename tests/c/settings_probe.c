/* The settings and cooldown windows with a window into their state, for the checks.

   This is the same code as build/mute-settings, built without its main
   function. It takes one-line commands on standard input (fields separated
   by tabs) and answers each with one line of JSON, so that
   tests/test_settings_window.py can press its buttons and read its labels
   inside a private virtual display. What the windows would ask of the
   desktop is answered from here instead: the probe never inspects input
   sources, never talks to IBus or the Shell, and "Start the filter" runs an
   inert command unless a check names another. */
#define MUTE_SETTINGS_NO_MAIN
#include "../../src/linux/settings.c"

#include "../../src/core/json.h"

static Preferences *shown;
static Intervention *popup;
static int popup_draws;   /* how often its ring was drawn */

static gboolean popup_drawn(GtkWidget *widget, cairo_t *cr, gpointer data)
{
    (void)widget;
    (void)cr;
    (void)data;
    popup_draws++;
    return FALSE;
}
static mute_desktop_code fake_code = MUTE_DESKTOP_REQUIRES_LOAD;
static gboolean fake_modal, finished;
static gchar **fake_command;
static int quits, launches;

static void fake_inspect(mute_desktop_status *status)
{
    memset(status, 0, sizeof(*status));
    status->code = fake_code;
    status->message_ru = "Метод ввода ещё не загружен. Запустите фильтр кнопкой ниже.";
    status->engines_ready = fake_code == MUTE_DESKTOP_SOURCE_ACTIVE;
}

static bool fake_modal_available(void)
{
    return fake_modal;
}

static gchar **fake_activation(void)
{
    launches++;
    if (fake_command)
        return g_strdupv(fake_command);
    gchar **inert = g_new0(gchar *, 2);
    inert[0] = g_strdup("/bin/true");
    return inert;
}

/* ---- answers ---- */

static void put_text(mute_buffer *out, const char *name, const char *value)
{
    mute_buffer_format(out, "\"%s\": ", name);
    mute_buffer_json_string(out, value ? value : "");
    mute_buffer_text(out, ", ");
}

static void put_flag(mute_buffer *out, const char *name, gboolean value)
{
    mute_buffer_format(out, "\"%s\": %s, ", name, value ? "true" : "false");
}

static void put_editor(mute_buffer *out, const char *name, GtkWidget *view)
{
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buffer, &start, &end);
    gchar *text = gtk_text_buffer_get_text(buffer, &start, &end, TRUE);
    put_text(out, name, text);
    g_free(text);
}

static void describe(mute_buffer *out)
{
    mute_buffer_text(out, "{");
    if (shown && shown->window) {
        Preferences *self = shown;
        GtkWidget *header = gtk_window_get_titlebar(GTK_WINDOW(self->window));
        put_text(out, "title", gtk_window_get_title(GTK_WINDOW(self->window)));
        put_text(out, "subtitle", gtk_header_bar_get_subtitle(GTK_HEADER_BAR(header)));
        put_text(out, "status", gtk_label_get_text(GTK_LABEL(self->status)));
        GtkStyleContext *banner = gtk_widget_get_style_context(self->status_box);
        put_text(out, "status_state", gtk_style_context_has_class(banner, "active")   ? "active"
                                      : gtk_style_context_has_class(banner, "paused") ? "paused"
                                                                                      : "");
        put_text(out, "message", gtk_label_get_text(GTK_LABEL(self->message)));
        put_text(out, "stats", gtk_label_get_text(GTK_LABEL(self->stats_summary)));
        put_text(out, "test_result", gtk_label_get_text(GTK_LABEL(self->test_result)));
        put_text(out, "pause_label", gtk_button_get_label(GTK_BUTTON(self->pause_button)));
        put_text(out, "save_label", gtk_button_get_label(GTK_BUTTON(self->save_button)));
        put_text(out, "ui_language", gtk_combo_box_get_active_id(GTK_COMBO_BOX(self->ui_language)));
        put_editor(out, "allow_words", self->allow_words);
        put_editor(out, "extra_words", self->extra_words);
        put_flag(out, "setup_visible", gtk_widget_get_visible(self->setup_button));
        put_flag(out, "setup_sensitive", gtk_widget_get_sensitive(self->setup_button));
        put_flag(out, "setup_pending", self->setup_pending);
        put_flag(out, "resume_sensitive", gtk_widget_get_sensitive(self->resume_button));
        put_flag(out, "reset_sensitive", gtk_widget_get_sensitive(self->reset_button));
        GtkWidget *tester = gtk_widget_get_ancestor(self->test_entry, GTK_TYPE_EXPANDER);
        put_flag(out, "tester_open", tester && gtk_expander_get_expanded(GTK_EXPANDER(tester)));
        const struct {
            const char *name;
            GtkWidget *widget;
        } switches[] = {{"enabled", self->enabled}, {"instant_trigger", self->instant_trigger},
                        {"erase_blocked", self->erase_blocked}, {"escalate", self->escalate}, {"beep", self->beep},
                        {"filter_ru", self->filter_ru}, {"filter_en", self->filter_en},
                        {"filter_abbreviations", self->filter_abbreviations}, {"track_stats", self->track_stats}};
        for (gsize index = 0; index < G_N_ELEMENTS(switches); index++)
            put_flag(out, switches[index].name, gtk_switch_get_active(GTK_SWITCH(switches[index].widget)));
        mute_buffer_format(out, "\"cooldown\": %d, \"pause_minutes\": %d, ",
                           gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(self->cooldown)),
                           gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(self->pause_minutes)));
    }
    if (popup) {
        put_flag(out, "popup_closed", popup->closed);
        put_flag(out, "popup_grabbed", popup->seat != NULL);
        mute_buffer_format(out, "\"popup_surfaces\": %d, ", popup->count);
        if (!popup->closed) {
            put_text(out, "popup_title", gtk_window_get_title(GTK_WINDOW(popup->surfaces[0])));
            put_text(out, "popup_countdown", gtk_label_get_text(GTK_LABEL(popup->countdowns[0])));
            put_text(out, "popup_line", gtk_label_get_text(GTK_LABEL(popup->line)));
            put_text(out, "popup_strike", popup->strike ? gtk_label_get_text(GTK_LABEL(popup->strike)) : "");
            if (popup->tallied)
                mute_buffer_format(out, "\"popup_tally\": [%ld, %ld, %ld], ", popup->tally[0], popup->tally[1],
                                   popup->tally[2]);
            mute_buffer_format(out, "\"popup_draws\": %d, ", popup_draws);
            put_flag(out, "popup_decorated", gtk_window_get_decorated(GTK_WINDOW(popup->surfaces[0])));
        }
    }
    /* What "Start the filter" runs outside the checks. */
    gchar **command = default_activation_command();
    mute_buffer_text(out, "\"activation\": [");
    for (gchar **item = command; *item; item++) {
        mute_buffer_text(out, item == command ? "" : ", ");
        mute_buffer_json_string(out, *item);
    }
    g_strfreev(command);
    mute_buffer_format(out, "], \"open\": %s, \"quits\": %d, \"launches\": %d}",
                       shown && shown->window ? "true" : "false", quits, launches);
}

/* ---- commands ---- */

static gboolean save_picture(GtkWidget *window, const char *path)
{
    GdkWindow *surface = gtk_widget_get_window(window);
    if (!surface)
        return FALSE;
    GdkPixbuf *picture = gdk_pixbuf_get_from_window(surface, 0, 0, gtk_widget_get_allocated_width(window),
                                                    gtk_widget_get_allocated_height(window));
    gboolean saved = picture && gdk_pixbuf_save(picture, path, "png", NULL, NULL);
    g_clear_object(&picture);
    return saved;
}

static gboolean set_value(Preferences *self, const char *name, const char *value)
{
    const struct {
        const char *name;
        GtkWidget *widget;
    } widgets[] = {{"enabled", self->enabled}, {"instant_trigger", self->instant_trigger},
                   {"erase_blocked", self->erase_blocked}, {"escalate", self->escalate}, {"beep", self->beep},
                   {"filter_ru", self->filter_ru}, {"filter_en", self->filter_en},
                   {"filter_abbreviations", self->filter_abbreviations}, {"track_stats", self->track_stats},
                   {"cooldown", self->cooldown}, {"pause_minutes", self->pause_minutes},
                   {"ui_language", self->ui_language}, {"allow_words", self->allow_words},
                   {"extra_words", self->extra_words}, {"test_entry", self->test_entry}};
    for (gsize index = 0; index < G_N_ELEMENTS(widgets); index++) {
        GtkWidget *widget = widgets[index].widget;
        if (strcmp(name, widgets[index].name))
            continue;
        if (GTK_IS_SWITCH(widget))
            gtk_switch_set_active(GTK_SWITCH(widget), !strcmp(value, "1"));
        else if (GTK_IS_SPIN_BUTTON(widget))
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(widget), g_ascii_strtod(value, NULL));
        else if (GTK_IS_COMBO_BOX(widget))
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(widget), value);
        else if (GTK_IS_TEXT_VIEW(widget))
            gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(widget)), value, -1);
        else
            gtk_entry_set_text(GTK_ENTRY(widget), value);
        return TRUE;
    }
    return FALSE;
}

static gboolean press(Preferences *self, const char *name)
{
    GtkWidget *button = !strcmp(name, "setup") ? self->setup_button
                        : !strcmp(name, "save") ? self->save_button
                        : !strcmp(name, "pause") ? self->pause_button
                        : !strcmp(name, "resume") ? self->resume_button
                        : !strcmp(name, "reset") ? self->reset_button
                        : NULL;
    if (button)
        gtk_button_clicked(GTK_BUTTON(button));
    else if (!strcmp(name, "test"))
        g_signal_emit_by_name(self->test_entry, "activate");
    else
        return FALSE;
    return TRUE;
}

static gboolean run_command(gchar **fields, guint count)
{
    const char *command = fields[0];
    gboolean window = shown && shown->window;
    if (!strcmp(command, "state")) {
        return TRUE;
    } else if (!strcmp(command, "open")) {
        if (window)
            gtk_widget_destroy(shown->window);
        shown = show_preferences(count > 1 && !strcmp(fields[1], "playground"));
    } else if (!strcmp(command, "close") && window) {
        gtk_widget_destroy(shown->window);
    } else if (!strcmp(command, "set") && count == 3 && window) {
        return set_value(shown, fields[1], fields[2]);
    } else if (!strcmp(command, "click") && count == 2 && window) {
        return press(shown, fields[1]);
    } else if (!strcmp(command, "resize") && count == 3 && window) {
        /* For the pictures in the documentation. */
        gtk_window_resize(GTK_WINDOW(shown->window), atoi(fields[1]), atoi(fields[2]));
    } else if (!strcmp(command, "refresh") && window) {
        update_status(shown);
    } else if (!strcmp(command, "desktop") && count == 2) {
        fake_code = (mute_desktop_code)g_ascii_strtoll(fields[1], NULL, 10);
    } else if (!strcmp(command, "modal") && count == 2) {
        fake_modal = !strcmp(fields[1], "1");
    } else if (!strcmp(command, "activation") && count > 1) {
        g_strfreev(fake_command);
        fake_command = g_strdupv(fields + 1);
    } else if (!strcmp(command, "popup") && (count == 2 || count == 3)) {
        popup = show_intervention(g_ascii_strtod(fields[1], NULL), count == 3 ? atoi(fields[2]) : 1);
        popup_draws = 0;
        g_signal_connect(popup->heroes[0], "draw", G_CALLBACK(popup_drawn), NULL);
    } else if (!strcmp(command, "popup-key") && count == 3 && popup && !popup->closed) {
        GdkEventKey event;
        memset(&event, 0, sizeof(event));
        event.type = GDK_KEY_PRESS;
        event.keyval = (guint)g_ascii_strtoull(fields[1], NULL, 10);
        event.state = (guint)g_ascii_strtoull(fields[2], NULL, 10);
        intervention_key(popup->surfaces[0], &event, popup);
    } else if (!strcmp(command, "picture") && count == 3) {
        GtkWidget *target = !strcmp(fields[1], "popup") ? (popup && !popup->closed ? popup->surfaces[0] : NULL)
                                                        : (window ? shown->window : NULL);
        return target && save_picture(target, fields[2]);
    } else {
        return FALSE;
    }
    return TRUE;
}

static gboolean probe_input(GIOChannel *channel, GIOCondition condition, gpointer data)
{
    (void)data;
    gchar *line = NULL;
    if ((condition & G_IO_IN) && g_io_channel_read_line(channel, &line, NULL, NULL, NULL) == G_IO_STATUS_NORMAL) {
        /* Only the line break goes: a trailing tab marks an empty last field. */
        line[strcspn(line, "\n")] = '\0';
        gchar **fields = g_strsplit(line, "\t", -1);
        guint count = g_strv_length(fields);
        for (guint index = 0; index < count; index++) {
            gchar *plain = g_strcompress(fields[index]);
            g_free(fields[index]);
            fields[index] = plain;
        }
        mute_buffer answer = {0};
        if (count && run_command(fields, count))
            describe(&answer);
        else
            mute_buffer_text(&answer, "{\"error\": \"unknown command\"}");
        fwrite(answer.data, 1, answer.length, stdout);
        putchar('\n');
        fflush(stdout);
        mute_buffer_free(&answer);
        g_strfreev(fields);
        g_free(line);
        return G_SOURCE_CONTINUE;
    }
    /* The checks have gone away: stop with them. */
    g_free(line);
    finished = TRUE;
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

int main(void)
{
    int status = prepare_toolkit();
    if (status)
        return status;
    inspect_desktop = fake_inspect;
    modal_available = fake_modal_available;
    activation_command = fake_activation;
    GIOChannel *channel = g_io_channel_unix_new(0);
    /* Other line breaks belong to the text of a field. */
    g_io_channel_set_line_term(channel, "\n", 1);
    g_io_add_watch(channel, G_IO_IN | G_IO_HUP | G_IO_ERR, probe_input, NULL);
    g_io_channel_unref(channel);
    puts("ready");
    fflush(stdout);
    /* Closing a window ends the main loop, as it ends the real program. */
    for (;;) {
        gtk_main();
        if (finished)
            break;
        quits++;
    }
    return 0;
}
