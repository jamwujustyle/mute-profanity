/* On-demand native preferences and cooldown windows.

   The input method runs separately. No window or timer exists while the
   filter is quietly waiting for keyboard input. */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <gtk/gtk.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../core/config.h"
#include "../core/files.h"
#include "../core/matcher.h"
#include "../core/stats.h"
#include "../core/texts.h"
#include "../core/unicode.h"
#include "../core/version.h"
#include "../core/wordlists.h"
#include "../core/words.h"
#include "desktop.h"
#include "install.h"
#include "modal.h"

static const char STYLE[] =
    ".page { padding: 22px; }\n"
    ".page-title { font-size: 25px; font-weight: 700; }\n"
    ".section-title { font-weight: 700; }\n"
    ".muted { opacity: 0.72; }\n"
    ".card { border: 1px solid alpha(@theme_fg_color, 0.13); border-radius: 10px;\n"
    "        background-color: alpha(@theme_base_color, 0.65); }\n"
    ".setting-row { padding: 10px 13px; }\n"
    ".word-editor { padding: 8px; }\n"
    ".hero { padding: 16px 18px; border-radius: 14px; border: 1px solid alpha(#668a79, 0.38);\n"
    "        background-image: linear-gradient(135deg, alpha(#668a79, 0.26), alpha(#345f51, 0.08)); }\n"
    ".chip { padding: 2px 9px; border-radius: 999px; font-size: 12px; font-weight: 700;\n"
    "        background-color: alpha(@theme_fg_color, 0.10); }\n"
    ".status { padding: 12px 14px; border-radius: 10px; background-color: alpha(@theme_fg_color, 0.06); }\n"
    ".status.active { background-color: alpha(#3fb37f, 0.14); }\n"
    ".status.paused { background-color: alpha(#e5a50a, 0.16); }\n"
    ".status-dot { font-size: 13px; color: alpha(@theme_fg_color, 0.45); }\n"
    ".status.active .status-dot { color: #3fb37f; }\n"
    ".status.paused .status-dot { color: #e5a50a; }\n"
    ".cooldown-screen { background-color: #14201a;\n"
    "    background-image: radial-gradient(circle farthest-corner at center, #26422f 0%, #16241c 52%, #0d1511 100%); }\n"
    ".cooldown-screen label { color: #f2f6f2; }\n"
    ".cooldown-screen .strike { padding: 5px 14px; border-radius: 999px; }\n"
    ".cooldown-screen .strike.heat-2 { color: #ff9f43; background-color: alpha(#ff9f43, 0.16); }\n"
    ".cooldown-screen .strike.heat-3 { color: #ff6b4a; background-color: alpha(#ff6b4a, 0.16); }\n"
    ".cooldown-screen .strike.heat-4 { color: #ff4d6d; background-color: alpha(#ff4d6d, 0.16); }\n";

/* What the windows ask of the desktop. The checks replace these to show a
   window in a chosen state without a real input method behind it. */
static void (*inspect_desktop)(mute_desktop_status *status) = mute_desktop_inspect;
static bool (*modal_available)(void) = mute_modal_available;
static gchar **(*activation_command)(void);

/* ---- small builders ---- */

static GtkWidget *new_label(const char *text, gboolean muted)
{
    GtkWidget *label = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_line_wrap(GTK_LABEL(label), TRUE);
    if (muted)
        gtk_style_context_add_class(gtk_widget_get_style_context(label), "muted");
    return label;
}

static GtkWidget *new_button(const char *label, GCallback callback, gpointer data, gboolean primary)
{
    GtkWidget *button = gtk_button_new_with_label(label);
    g_signal_connect(button, "clicked", callback, data);
    if (primary)
        gtk_style_context_add_class(gtk_widget_get_style_context(button), "suggested-action");
    return button;
}

static GtkWidget *new_card(void)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(box), "card");
    return box;
}

static GtkWidget *new_switch(gboolean active)
{
    GtkWidget *toggle = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(toggle), active);
    return toggle;
}

static GtkWidget *new_spin(int low, int high, int value)
{
    GtkWidget *spin = gtk_spin_button_new_with_range(low, high, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), value);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(spin), TRUE);
    gtk_entry_set_width_chars(GTK_ENTRY(spin), 3);
    return spin;
}

/* A titled line in a card: the text on the left, the control on the right. */
static void add_row(GtkWidget *card, GtkWidget *title, GtkWidget *control, const char *description)
{
    GList *children = gtk_container_get_children(GTK_CONTAINER(card));
    if (children)
        gtk_box_pack_start(GTK_BOX(card), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
    g_list_free(children);
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 15);
    gtk_style_context_add_class(gtk_widget_get_style_context(row), "setting-row");
    GtkWidget *text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_box_pack_start(GTK_BOX(text), title, FALSE, FALSE, 0);
    if (description) {
        GtkWidget *subtitle = new_label(description, TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(subtitle), 42);
        gtk_box_pack_start(GTK_BOX(text), subtitle, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(row), text, TRUE, TRUE, 0);
    gtk_widget_set_valign(control, GTK_ALIGN_CENTER);
    gtk_box_pack_end(GTK_BOX(row), control, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), row, FALSE, FALSE, 0);
}

/* The app's mark, drawn rather than loaded: a speech bubble holding a pause
   sign, as in assets/mute-profanity.svg, sharp at any size. */
static gboolean logo_draw(GtkWidget *area, cairo_t *cr, gpointer data)
{
    (void)data;
    int width = gtk_widget_get_allocated_width(area), height = gtk_widget_get_allocated_height(area);
    double side = width < height ? width : height;
    cairo_translate(cr, (width - side) / 2, (height - side) / 2);
    cairo_scale(cr, side / 128, side / 128);
    const double left = 8, right = 120, corner = 29;
    cairo_new_sub_path(cr);
    cairo_arc(cr, right - corner, left + corner, corner, -G_PI / 2, 0);
    cairo_arc(cr, right - corner, right - corner, corner, 0, G_PI / 2);
    cairo_arc(cr, left + corner, right - corner, corner, G_PI / 2, G_PI);
    cairo_arc(cr, left + corner, left + corner, corner, G_PI, 1.5 * G_PI);
    cairo_close_path(cr);
    cairo_pattern_t *shade = cairo_pattern_create_linear(left, left, right, right);
    cairo_pattern_add_color_stop_rgb(shade, 0, 0.400, 0.541, 0.475);
    cairo_pattern_add_color_stop_rgb(shade, 1, 0.204, 0.373, 0.318);
    cairo_set_source(cr, shade);
    cairo_fill(cr);
    cairo_pattern_destroy(shade);
    /* The bubble with its tail at the lower left. */
    cairo_move_to(cr, 37, 39);
    cairo_arc(cr, 91, 47, 8, -G_PI / 2, 0);
    cairo_arc(cr, 91, 77, 8, 0, G_PI / 2);
    cairo_line_to(cr, 63, 85);
    cairo_line_to(cr, 43, 99);
    cairo_line_to(cr, 43, 85);
    cairo_arc(cr, 37, 77, 8, G_PI / 2, G_PI);
    cairo_arc(cr, 37, 47, 8, G_PI, 1.5 * G_PI);
    cairo_close_path(cr);
    cairo_set_source_rgb(cr, 0.953, 0.973, 0.929);
    cairo_fill(cr);
    cairo_set_line_width(cr, 8);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_source_rgb(cr, 0.271, 0.427, 0.357);
    cairo_move_to(cr, 53, 53);
    cairo_line_to(cr, 53, 72);
    cairo_move_to(cr, 73, 53);
    cairo_line_to(cr, 73, 72);
    cairo_stroke(cr);
    return FALSE;
}

/* A card under its heading. */
static void add_section(GtkWidget *page, const char *title, GtkWidget *card)
{
    GtkWidget *section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 7);
    GtkWidget *heading = new_label(title, FALSE);
    gtk_style_context_add_class(gtk_widget_get_style_context(heading), "section-title");
    gtk_box_pack_start(GTK_BOX(section), heading, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(section), card, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), section, FALSE, FALSE, 0);
}

static void set_label(GtkWidget *label, char *text)
{
    gtk_label_set_text(GTK_LABEL(label), text);
    free(text);
}

/* "HH:MM" in local time. */
static void clock_text(double moment, char text[8])
{
    time_t seconds = (time_t)moment;
    struct tm local;
    text[0] = '\0';
    if (localtime_r(&seconds, &local))
        strftime(text, 8, "%H:%M", &local);
}

/* ---- preferences ---- */

typedef struct {
    GtkWidget *window;
    mute_settings settings;
    mute_language language;
    gboolean setup_pending;
    guint status_timer;
    GtkWidget *status, *status_box, *setup_button, *enabled, *instant_trigger, *erase_blocked, *cooldown, *escalate, *beep;
    GtkWidget *filter_ru, *filter_en, *filter_abbreviations, *allow_words, *extra_words, *track_stats;
    GtkWidget *stats_summary, *reset_button, *pause_minutes, *ui_language, *test_entry, *test_result, *message;
    GtkWidget *pause_button, *resume_button, *save_button;
} Preferences;

#define TR(key) mute_tr(self->language, MUTE_T_##key)

static void refresh_status(Preferences *self);

/* The lines of a word editor, split at every kind of line break. Free with g_strfreev. */
static gchar **editor_lines(GtkWidget *view)
{
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buffer, &start, &end);
    gchar *text = gtk_text_buffer_get_text(buffer, &start, &end, TRUE);
    GPtrArray *lines = g_ptr_array_new();
    const gchar *line = text;
    for (const gchar *cursor = text; *cursor; cursor = g_utf8_next_char(cursor)) {
        gunichar character = g_utf8_get_char(cursor);
        if ((character >= 0x0a && character <= 0x0d) || (character >= 0x1c && character <= 0x1e) || character == 0x85
            || character == 0x2028 || character == 0x2029) {
            g_ptr_array_add(lines, g_strndup(line, (gsize)(cursor - line)));
            line = g_utf8_next_char(cursor);
        }
    }
    g_ptr_array_add(lines, g_strdup(line));
    g_ptr_array_add(lines, NULL);
    g_free(text);
    return (gchar **)g_ptr_array_free(lines, FALSE);
}

/* The settings as the window shows them, on top of what is saved now, so
   that fields changed by the background process since the window opened
   survive. False with a message when a personal word cannot be saved. */
static gboolean read_settings(Preferences *self, mute_settings *out, char **problem)
{
    gchar **lines[2] = {editor_lines(self->allow_words), editor_lines(self->extra_words)};
    char **cleaned[2] = {NULL, NULL};
    size_t counts[2] = {0, 0};
    mute_word_issue issue = MUTE_WORD_OK;
    for (int index = 0; index < 2 && issue == MUTE_WORD_OK; index++)
        issue = mute_words_clean((const char *const *)lines[index], g_strv_length(lines[index]), index == 1,
                                 &cleaned[index], &counts[index]);
    g_strfreev(lines[0]);
    g_strfreev(lines[1]);
    if (issue != MUTE_WORD_OK) {
        *problem = mute_strdup(mute_tr(self->language, mute_tr_word_issue(issue)));
        mute_words_free(cleaned[0], counts[0]);
        return FALSE;
    }
    mute_settings_load(out);
    out->enabled = gtk_switch_get_active(GTK_SWITCH(self->enabled));
    out->instant_trigger = gtk_switch_get_active(GTK_SWITCH(self->instant_trigger));
    out->erase_blocked = gtk_switch_get_active(GTK_SWITCH(self->erase_blocked));
    out->cooldown_seconds = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(self->cooldown));
    out->escalate = gtk_switch_get_active(GTK_SWITCH(self->escalate));
    out->filter_ru = gtk_switch_get_active(GTK_SWITCH(self->filter_ru));
    out->filter_en = gtk_switch_get_active(GTK_SWITCH(self->filter_en));
    out->beep = gtk_switch_get_active(GTK_SWITCH(self->beep));
    out->filter_abbreviations = gtk_switch_get_active(GTK_SWITCH(self->filter_abbreviations));
    out->track_stats = gtk_switch_get_active(GTK_SWITCH(self->track_stats));
    out->pause_minutes = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(self->pause_minutes));
    const gchar *language = gtk_combo_box_get_active_id(GTK_COMBO_BOX(self->ui_language));
    g_strlcpy(out->ui_language, language ? language : "auto", sizeof(out->ui_language));
    mute_settings_set_words(&out->allow_words, &out->allow_count, (const char *const *)cleaned[0], counts[0]);
    mute_settings_set_words(&out->extra_words, &out->extra_count, (const char *const *)cleaned[1], counts[1]);
    mute_words_free(cleaned[0], counts[0]);
    mute_words_free(cleaned[1], counts[1]);
    mute_settings_validate(out);
    return TRUE;
}

/* Save what the window shows; `paused_until` below zero leaves the pause as it is. */
static gboolean persist(Preferences *self, double paused_until)
{
    mute_settings updated;
    char *problem = NULL;
    if (read_settings(self, &updated, &problem)) {
        if (paused_until >= 0)
            updated.paused_until = paused_until;
        if (mute_settings_save(&updated)) {
            mute_settings_free(&self->settings);
            self->settings = updated;
            refresh_status(self);
            return TRUE;
        }
        problem = mute_strdup(g_strerror(errno));
        mute_settings_free(&updated);
    }
    set_label(self->message, mute_tr_format(self->language, MUTE_T_SAVE_FAILED, "error", problem, NULL));
    free(problem);
    return FALSE;
}

static void save_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    Preferences *self = data;
    if (persist(self, -1))
        gtk_label_set_text(GTK_LABEL(self->message), TR(SAVED));
}

static void pause_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    Preferences *self = data;
    int minutes = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(self->pause_minutes));
    if (persist(self, mute_wall_clock() + minutes * 60.0)) {
        gchar *count = g_strdup_printf("%d", minutes);
        set_label(self->message, mute_tr_format(self->language, MUTE_T_PAUSED, "minutes", count, NULL));
        g_free(count);
    }
}

static void resume_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    Preferences *self = data;
    if (persist(self, 0))
        gtk_label_set_text(GTK_LABEL(self->message), TR(RESUMED));
}

static void pause_length_changed(GtkSpinButton *spin, gpointer data)
{
    Preferences *self = data;
    gchar *count = g_strdup_printf("%d", gtk_spin_button_get_value_as_int(spin));
    char *label = mute_tr_format(self->language, MUTE_T_PAUSE_BUTTON, "minutes", count, NULL);
    gtk_button_set_label(GTK_BUTTON(self->pause_button), label);
    free(label);
    g_free(count);
}

static void refresh_stats(Preferences *self)
{
    mute_stats_summary summary;
    mute_stats_summary_for(mute_day_today(), &summary);
    if (!summary.since[0]) {
        gtk_label_set_text(GTK_LABEL(self->stats_summary), TR(STATS_NONE));
    } else {
        gchar *today = g_strdup_printf("%ld", summary.today), *week = g_strdup_printf("%ld", summary.week);
        gchar *total = g_strdup_printf("%ld", summary.total), *clean = g_strdup_printf("%ld", summary.clean_days);
        gchar *best = g_strdup_printf("%ld", summary.best_clean_days);
        char *counts = mute_tr_format(self->language, MUTE_T_STATS_COUNTS, "today", today, "week", week, "total", total, NULL);
        char *runs = mute_tr_format(self->language, MUTE_T_STATS_CLEAN, "clean", clean, "best", best, NULL);
        gchar *text = g_strconcat(counts, "\n", runs, NULL);
        gtk_label_set_text(GTK_LABEL(self->stats_summary), text);
        g_free(text);
        free(counts);
        free(runs);
        g_free(today);
        g_free(week);
        g_free(total);
        g_free(clean);
        g_free(best);
    }
    gtk_widget_set_sensitive(self->reset_button, summary.since[0] != '\0');
}

static void reset_stats_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    Preferences *self = data;
    mute_settings current;
    mute_settings_load(&current);
    gboolean done = mute_stats_reset(current.track_stats, mute_day_today());
    mute_settings_free(&current);
    if (!done) {
        gtk_label_set_text(GTK_LABEL(self->message), g_strerror(errno));
        return;
    }
    refresh_stats(self);
    gtk_label_set_text(GTK_LABEL(self->message), TR(STATS_RESET_DONE));
}

/* Colour the status line: "active", "paused", or neither while the filter is not working. */
static void status_state(Preferences *self, const char *state)
{
    GtkStyleContext *style = gtk_widget_get_style_context(self->status_box);
    gtk_style_context_remove_class(style, "active");
    gtk_style_context_remove_class(style, "paused");
    if (state)
        gtk_style_context_add_class(style, state);
}

static void refresh_status(Preferences *self)
{
    refresh_stats(self);
    status_state(self, NULL);
    if (self->setup_pending) {
        gtk_label_set_text(GTK_LABEL(self->status), TR(STATUS_LOADING));
        gtk_widget_set_sensitive(self->setup_button, FALSE);
        return;
    }
    mute_desktop_status activation;
    inspect_desktop(&activation);
    gboolean ready = activation.code == MUTE_DESKTOP_SOURCE_ACTIVE;
    gboolean paused = self->settings.paused_until > mute_wall_clock();
    if (!ready) {
        gtk_label_set_text(GTK_LABEL(self->status), mute_desktop_message(&activation, self->language));
    } else if (!self->settings.enabled) {
        gtk_label_set_text(GTK_LABEL(self->status), TR(STATUS_DISABLED));
    } else if (paused) {
        char until[8];
        clock_text(self->settings.paused_until, until);
        set_label(self->status, mute_tr_format(self->language, MUTE_T_STATUS_PAUSED, "time", until, NULL));
        status_state(self, "paused");
    } else if (modal_available()) {
        gtk_label_set_text(GTK_LABEL(self->status), TR(STATUS_ACTIVE));
        status_state(self, "active");
    } else {
        gchar *text = g_strconcat(TR(STATUS_ACTIVE), "\n", TR(STATUS_MODAL_PENDING), NULL);
        gtk_label_set_text(GTK_LABEL(self->status), text);
        g_free(text);
        status_state(self, "active");
    }
    mute_desktop_status_clear(&activation);
    gtk_widget_set_sensitive(self->setup_button, TRUE);
    gtk_widget_set_visible(self->setup_button, !ready || !self->settings.enabled);
    gtk_widget_set_sensitive(self->resume_button, paused);
}

static gboolean update_status(gpointer data)
{
    Preferences *self = data;
    mute_settings_free(&self->settings);
    mute_settings_load(&self->settings);
    refresh_status(self);
    return G_SOURCE_CONTINUE;
}

static void open_keyboard_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    Preferences *self = data;
    gchar *arguments[] = {(gchar *)"gnome-control-center", (gchar *)"keyboard", NULL};
    if (!g_spawn_async(NULL, arguments, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                       NULL, NULL, NULL, NULL))
        gtk_label_set_text(GTK_LABEL(self->message), TR(KEYBOARD_FALLBACK));
}

static void open_dictionaries_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    Preferences *self = data;
    char *directory = mute_wordlist_dir();
    gchar *arguments[] = {(gchar *)"xdg-open", directory, NULL};
    if (!mute_directory_create(directory)
        || !g_spawn_async(NULL, arguments, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                          NULL, NULL, NULL, NULL))
        set_label(self->message, mute_tr_format(self->language, MUTE_T_DICTIONARY_FOLDER, "path", directory, NULL));
    free(directory);
}

static void activation_finished(GObject *source, GAsyncResult *result, gpointer data)
{
    Preferences *self = data;
    GSubprocess *process = G_SUBPROCESS(source);
    gchar *output = NULL, *errors = NULL;
    GError *error = NULL;
    self->setup_pending = FALSE;
    gboolean finished = g_subprocess_communicate_utf8_finish(process, result, &output, &errors, &error);
    if (!self->window) {
        /* The window was closed while the filter was starting. */
        g_clear_error(&error);
    } else if (!finished) {
        gtk_label_set_text(GTK_LABEL(self->message), error->message);
        g_error_free(error);
    } else if (g_subprocess_get_successful(process)) {
        gtk_label_set_text(GTK_LABEL(self->message), TR(ACTIVATION_DONE));
    } else {
        const gchar *said = errors && *g_strstrip(errors) ? errors : output && *g_strstrip(output) ? output : TR(ACTIVATION_FAILED);
        gtk_label_set_text(GTK_LABEL(self->message), said);
    }
    g_free(output);
    g_free(errors);
    if (self->window)
        refresh_status(self);
}

/* The command that loads the input method and switches the sources. */
static gchar **default_activation_command(void)
{
    gchar **command = g_new0(gchar *, 3);
    command[0] = mute_install_sibling(MUTE_CLI_PROGRAM);
    command[1] = g_strdup("on");
    return command;
}

static void activate_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    Preferences *self = data;
    if (self->setup_pending)
        return;
    gtk_switch_set_active(GTK_SWITCH(self->enabled), TRUE);
    if (!persist(self, 0))
        return;
    gchar **command = activation_command ? activation_command() : default_activation_command();
    GError *error = NULL;
    GSubprocess *process = command[0] ? g_subprocess_newv((const gchar *const *)command,
                                                          G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, &error)
                                      : NULL;
    g_strfreev(command);
    if (!process) {
        gtk_label_set_text(GTK_LABEL(self->message), error ? error->message : TR(ACTIVATION_FAILED));
        g_clear_error(&error);
        return;
    }
    self->setup_pending = TRUE;
    refresh_status(self);
    g_subprocess_communicate_utf8_async(process, NULL, NULL, activation_finished, self);
    g_object_unref(process);
}

/* What the rules shown in the window do with a word. Nothing is saved. */
static void test_word(GtkWidget *widget, gpointer data)
{
    (void)widget;
    Preferences *self = data;
    gchar *value = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(self->test_entry))));
    if (!*value) {
        gtk_label_set_text(GTK_LABEL(self->test_result), TR(TESTER_EMPTY));
        g_free(value);
        return;
    }
    mute_settings shown;
    char *problem = NULL;
    if (!read_settings(self, &shown, &problem)) {
        set_label(self->test_result, mute_tr_format(self->language, MUTE_T_TESTER_FAILED, "error", problem, NULL));
        free(problem);
        g_free(value);
        return;
    }
    char *directory = mute_wordlist_dir();
    mute_wordlists *lists = mute_wordlists_new(directory);
    mute_wordlists_reload(lists);
    mute_matcher *matcher = mute_matcher_new(&shown, lists);
    mute_text text = {0};
    mute_utf8_decode(value, strlen(value), &text);
    mute_verdict verdict = mute_judge(matcher, &shown, text.data, text.length);
    if (!verdict.match) {
        gtk_label_set_text(GTK_LABEL(self->test_result), TR(TESTER_ALLOWED));
    } else {
        char *rule = mute_tr_rule(self->language, verdict.match);
        set_label(self->test_result, mute_tr_format(self->language, verdict.immediate ? MUTE_T_TESTER_BLOCKED_NOW
                                                                                      : MUTE_T_TESTER_BLOCKED_END,
                                                    "rule", rule, NULL));
        free(rule);
    }
    mute_text_free(&text);
    mute_matcher_free(matcher);
    mute_wordlists_free(lists);
    free(directory);
    mute_settings_free(&shown);
    g_free(value);
}

static GtkWidget *word_editor(GtkWidget *page, const char *title, const char *hint, char **words, size_t count)
{
    GtkWidget *section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    GtkWidget *heading = new_label(title, FALSE);
    gtk_style_context_add_class(gtk_widget_get_style_context(heading), "section-title");
    gtk_box_pack_start(GTK_BOX(section), heading, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(section), new_label(hint, TRUE), FALSE, FALSE, 0);
    GtkWidget *view = gtk_text_view_new();
    /* These boxes hold words that the filter itself would stop: no input method here. */
    g_object_set(view, "im-module", "gtk-im-context-simple", NULL);
    GString *text = g_string_new(NULL);
    for (size_t index = 0; index < count; index++)
        g_string_append_printf(text, "%s%s", index ? "\n" : "", words[index]);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)), text->str, -1);
    g_string_free(text, TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(view), FALSE);
    gtk_style_context_add_class(gtk_widget_get_style_context(view), "word-editor");
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 66);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 100);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(scroll), view);
    gtk_box_pack_start(GTK_BOX(section), scroll, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), section, FALSE, FALSE, 0);
    return view;
}

/* A folding section with a button under its texts. Returns the content box. */
static GtkWidget *expander(GtkWidget *page, const char *title, gboolean open)
{
    GtkWidget *section = gtk_expander_new(title);
    gtk_expander_set_expanded(GTK_EXPANDER(section), open);
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(content, 10);
    gtk_container_add(GTK_CONTAINER(section), content);
    gtk_box_pack_start(GTK_BOX(page), section, FALSE, FALSE, 0);
    return content;
}

static void preferences_destroyed(GtkWidget *window, gpointer data)
{
    (void)window;
    Preferences *self = data;
    if (self->status_timer)
        g_source_remove(self->status_timer);
    self->status_timer = 0;
    self->window = NULL;
    gtk_main_quit();
}

static Preferences *preferences_new(gboolean playground)
{
    Preferences *self = g_new0(Preferences, 1);
    mute_settings_load(&self->settings);
    self->language = mute_language_resolve(self->settings.ui_language);
    const mute_settings *settings = &self->settings;

    self->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(self->window), "Тише / Mute");
    gtk_window_set_default_size(GTK_WINDOW(self->window), 600, 700);
    gtk_widget_set_size_request(self->window, 470, 420);
    gtk_window_set_position(GTK_WINDOW(self->window), GTK_WIN_POS_CENTER);
    g_signal_connect(self->window, "destroy", G_CALLBACK(preferences_destroyed), self);
    GtkWidget *header = gtk_header_bar_new();
    gtk_header_bar_set_title(GTK_HEADER_BAR(header), "Тише / Mute");
    gtk_header_bar_set_subtitle(GTK_HEADER_BAR(header), TR(SUBTITLE));
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(header), TRUE);
    gtk_window_set_titlebar(GTK_WINDOW(self->window), header);

    GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(self->window), outer);
    GtkWidget *scroller = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_box_pack_start(GTK_BOX(outer), scroller, TRUE, TRUE, 0);
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 18);
    gtk_style_context_add_class(gtk_widget_get_style_context(page), "page");
    gtk_container_add(GTK_CONTAINER(scroller), page);

    /* The mark, what the app is for, and which version this is. */
    GtkWidget *hero = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_style_context_add_class(gtk_widget_get_style_context(hero), "hero");
    GtkWidget *logo = gtk_drawing_area_new();
    gtk_widget_set_size_request(logo, 68, 68);
    gtk_widget_set_valign(logo, GTK_ALIGN_CENTER);
    g_signal_connect(logo, "draw", G_CALLBACK(logo_draw), NULL);
    gtk_box_pack_start(GTK_BOX(hero), logo, FALSE, FALSE, 0);
    GtkWidget *intro = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_widget_set_valign(intro, GTK_ALIGN_CENTER);
    GtkWidget *title = new_label(TR(HEADING), FALSE);
    gtk_style_context_add_class(gtk_widget_get_style_context(title), "page-title");
    gtk_box_pack_start(GTK_BOX(intro), title, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(intro), new_label(TR(INTRO), TRUE), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hero), intro, TRUE, TRUE, 0);
    GtkWidget *version = gtk_label_new(MUTE_VERSION);
    gtk_style_context_add_class(gtk_widget_get_style_context(version), "chip");
    gtk_widget_set_valign(version, GTK_ALIGN_START);
    gtk_box_pack_end(GTK_BOX(hero), version, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), hero, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), new_label(TR(INTRO_DETAIL), TRUE), FALSE, FALSE, 0);

    /* The state of the filter, with a dot that takes its colour. */
    self->status_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_style_context_add_class(gtk_widget_get_style_context(self->status_box), "status");
    GtkWidget *dot = gtk_label_new("●");
    gtk_style_context_add_class(gtk_widget_get_style_context(dot), "status-dot");
    gtk_widget_set_valign(dot, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(self->status_box), dot, FALSE, FALSE, 0);
    self->status = new_label("", FALSE);
    gtk_box_pack_start(GTK_BOX(self->status_box), self->status, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(page), self->status_box, FALSE, FALSE, 0);
    self->setup_button = new_button(TR(START_BUTTON), G_CALLBACK(activate_clicked), self, TRUE);
    gtk_widget_set_halign(self->setup_button, GTK_ALIGN_START);
    gtk_widget_set_no_show_all(self->setup_button, TRUE);
    gtk_box_pack_start(GTK_BOX(page), self->setup_button, FALSE, FALSE, 0);

    GtkWidget *behavior = new_card();
    self->enabled = new_switch(settings->enabled);
    add_row(behavior, new_label(TR(ENABLED), FALSE), self->enabled, NULL);
    self->instant_trigger = new_switch(settings->instant_trigger);
    add_row(behavior, new_label(TR(INSTANT), FALSE), self->instant_trigger, TR(INSTANT_HINT));
    self->erase_blocked = new_switch(settings->erase_blocked);
    add_row(behavior, new_label(TR(ERASE), FALSE), self->erase_blocked, TR(ERASE_HINT));
    self->cooldown = new_spin(MUTE_COOLDOWN_MIN, MUTE_COOLDOWN_MAX, settings->cooldown_seconds);
    add_row(behavior, new_label(TR(COOLDOWN), FALSE), self->cooldown, NULL);
    self->escalate = new_switch(settings->escalate);
    add_row(behavior, new_label(TR(ESCALATE), FALSE), self->escalate, TR(ESCALATE_HINT));
    self->beep = new_switch(settings->beep);
    add_row(behavior, new_label(TR(BEEP), FALSE), self->beep, NULL);
    add_section(page, TR(WIN_BEHAVIOR), behavior);

    GtkWidget *languages = new_card();
    self->filter_ru = new_switch(settings->filter_ru);
    self->filter_en = new_switch(settings->filter_en);
    self->filter_abbreviations = new_switch(settings->filter_abbreviations);
    add_row(languages, new_label(TR(FILTER_RU), FALSE), self->filter_ru, NULL);
    add_row(languages, new_label(TR(FILTER_EN), FALSE), self->filter_en, NULL);
    add_row(languages, new_label(TR(ABBREVIATIONS), FALSE), self->filter_abbreviations, TR(ABBREVIATIONS_HINT));
    add_section(page, TR(WIN_FILTER), languages);

    self->allow_words = word_editor(page, TR(ALLOW_TITLE), TR(ALLOW_HINT), settings->allow_words, settings->allow_count);
    self->extra_words = word_editor(page, TR(EXTRA_TITLE), TR(EXTRA_HINT), settings->extra_words, settings->extra_count);

    GtkWidget *progress = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    GtkWidget *heading = new_label(TR(STATS_TITLE), FALSE);
    gtk_style_context_add_class(gtk_widget_get_style_context(heading), "section-title");
    gtk_box_pack_start(GTK_BOX(progress), heading, FALSE, FALSE, 0);
    GtkWidget *counters = new_card();
    self->track_stats = new_switch(settings->track_stats);
    add_row(counters, new_label(TR(TRACK_STATS), FALSE), self->track_stats, TR(TRACK_STATS_HINT));
    self->stats_summary = new_label("", FALSE);
    gtk_label_set_max_width_chars(GTK_LABEL(self->stats_summary), 42);
    self->reset_button = new_button(TR(STATS_RESET), G_CALLBACK(reset_stats_clicked), self, FALSE);
    add_row(counters, self->stats_summary, self->reset_button, NULL);
    gtk_box_pack_start(GTK_BOX(progress), counters, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), progress, FALSE, FALSE, 0);

    GtkWidget *other = new_card();
    self->pause_minutes = new_spin(MUTE_PAUSE_MIN, MUTE_PAUSE_MAX, settings->pause_minutes);
    g_signal_connect(self->pause_minutes, "value-changed", G_CALLBACK(pause_length_changed), self);
    add_row(other, new_label(TR(PAUSE_MINUTES), FALSE), self->pause_minutes, NULL);
    self->ui_language = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(self->ui_language), "auto", TR(LANGUAGE_AUTO));
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(self->ui_language), "en", TR(LANGUAGE_EN));
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(self->ui_language), "ru", TR(LANGUAGE_RU));
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(self->ui_language), settings->ui_language);
    add_row(other, new_label(TR(UI_LANGUAGE), FALSE), self->ui_language, TR(UI_LANGUAGE_HINT));
    add_section(page, TR(WIN_OTHER), other);

    GtkWidget *content = expander(page, TR(DICTIONARIES_TITLE), FALSE);
    gtk_box_pack_start(GTK_BOX(content), new_label(TR(DICTIONARIES_TEXT), FALSE), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), new_label(TR(DICTIONARIES_NOTE), TRUE), FALSE, FALSE, 0);
    GtkWidget *button = new_button(TR(OPEN_DICTIONARIES), G_CALLBACK(open_dictionaries_clicked), self, FALSE);
    gtk_widget_set_halign(button, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(content), button, FALSE, FALSE, 0);

    content = expander(page, TR(WHERE_TITLE), FALSE);
    gtk_box_pack_start(GTK_BOX(content), new_label(TR(WHERE_TEXT), FALSE), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), new_label(TR(WHERE_NOTE), TRUE), FALSE, FALSE, 0);
    button = new_button(TR(KEYBOARD_SETTINGS), G_CALLBACK(open_keyboard_clicked), self, FALSE);
    gtk_widget_set_halign(button, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(content), button, FALSE, FALSE, 0);

    content = expander(page, TR(TESTER_TITLE), playground);
    gtk_box_set_spacing(GTK_BOX(content), 8);
    self->test_entry = gtk_entry_new();
    g_object_set(self->test_entry, "im-module", "gtk-im-context-simple", NULL);
    gtk_entry_set_placeholder_text(GTK_ENTRY(self->test_entry), TR(TESTER_PLACEHOLDER));
    gtk_entry_set_input_purpose(GTK_ENTRY(self->test_entry), GTK_INPUT_PURPOSE_FREE_FORM);
    g_signal_connect(self->test_entry, "activate", G_CALLBACK(test_word), self);
    GtkWidget *test_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(test_row), self->test_entry, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(test_row), new_button(TR(TESTER_BUTTON), G_CALLBACK(test_word), self, FALSE), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), test_row, FALSE, FALSE, 0);
    self->test_result = new_label(TR(TESTER_NOTE), TRUE);
    gtk_box_pack_start(GTK_BOX(content), self->test_result, FALSE, FALSE, 0);

    GtkWidget *privacy = new_label(TR(PRIVACY), TRUE);
    gtk_label_set_justify(GTK_LABEL(privacy), GTK_JUSTIFY_LEFT);
    gtk_box_pack_start(GTK_BOX(page), privacy, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(outer), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
    GtkWidget *footer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 7);
    gtk_widget_set_margin_start(footer, 18);
    gtk_widget_set_margin_end(footer, 18);
    gtk_widget_set_margin_top(footer, 12);
    gtk_widget_set_margin_bottom(footer, 12);
    self->message = new_label("", FALSE);
    gtk_box_pack_start(GTK_BOX(footer), self->message, FALSE, FALSE, 0);
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gchar *minutes = g_strdup_printf("%d", settings->pause_minutes);
    char *pause_label = mute_tr_format(self->language, MUTE_T_PAUSE_BUTTON, "minutes", minutes, NULL);
    self->pause_button = new_button(pause_label, G_CALLBACK(pause_clicked), self, FALSE);
    free(pause_label);
    g_free(minutes);
    self->resume_button = new_button(TR(RESUME_BUTTON), G_CALLBACK(resume_clicked), self, FALSE);
    self->save_button = new_button(TR(SAVE_BUTTON), G_CALLBACK(save_clicked), self, TRUE);
    gtk_box_pack_start(GTK_BOX(actions), self->pause_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), self->resume_button, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(actions), self->save_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(footer), actions, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(outer), footer, FALSE, FALSE, 0);

    refresh_status(self);
    self->status_timer = g_timeout_add_seconds(3, update_status, self);
    return self;
}

/* ---- the cooldown window, used where the Shell extension is absent ---- */

enum { MAX_SURFACES = 16, BURST_GLYPHS = 18 };

/* What the page says under its title. The count of reactions picks the line,
   so two in a row never read the same. English on purpose, like the page. */
static const char *const COOLDOWN_LINES[] = {
    "Profanity blocked. Take a breath and rephrase.",
    "That word didn't make it. Find a better one.",
    "Say what you mean, minus the swearing.",
    "Breathe out. Then type the clean version.",
    "You have sharper words than that one.",
    "Blocked. The sentence works without it.",
    "Count down, cool down, rephrase.",
};

/* The ring and the strike label: hotter with every quick repeat. */
static const double COOLDOWN_ACCENTS[][3] = {
    {1.000, 0.784, 0.341}, {1.000, 0.624, 0.263}, {1.000, 0.420, 0.290}, {1.000, 0.302, 0.427}};
static const double COOLDOWN_CREAM[3] = {0.949, 0.965, 0.949};
/* The symbols a comic strip prints instead of a swear word. */
static const char COOLDOWN_GLYPHS[] = "#@$%&!*?";
static const double BURST_SECONDS = 1.25, POP_SECONDS = 0.4, FADE_DELAY = 0.12, FADE_SECONDS = 0.4;
/* One slow breath of the glow behind the ring, in seconds. */
static const double BREATH_SECONDS = 5;

typedef struct {
    GtkWidget *surfaces[MAX_SURFACES], *countdowns[MAX_SURFACES], *heroes[MAX_SURFACES], *texts[MAX_SURFACES];
    GtkWidget *line, *strike;        /* on the first surface, for the checks */
    double scales[MAX_SURFACES];
    int count, strikes;
    gboolean tallied, animated;
    long tally[3];                   /* today, the last seven days, the longest clean run */
    double start, deadline, duration;
    guint timer;
    gboolean closed;
    GdkSeat *seat;
} Intervention;

static void countdown_text(Intervention *self, double remaining)
{
    long count = (long)ceil(remaining > 0 ? remaining : 0);
    gchar *text = g_strdup_printf("Try again in %ld %s.", count, count == 1 ? "second" : "seconds");
    for (int index = 0; index < self->count; index++)
        gtk_label_set_text(GTK_LABEL(self->countdowns[index]), text);
    g_free(text);
}

/* A repeatable number from 0 to 1 for each seed: the burst needs no random state. */
static double unit_noise(unsigned seed)
{
    seed = seed * 747796405u + 2891336453u;
    seed ^= seed >> 16;
    seed *= 2246822519u;
    seed ^= seed >> 13;
    return (seed & 0xffffffu) / 16777216.0;
}

/* Bold text of the given pixel size with its ink centred on the current point. */
static void hero_text(cairo_t *cr, GtkWidget *area, const char *text, double size)
{
    PangoLayout *layout = gtk_widget_create_pango_layout(area, text);
    PangoFontDescription *font =
        pango_font_description_copy(pango_context_get_font_description(pango_layout_get_context(layout)));
    pango_font_description_set_weight(font, PANGO_WEIGHT_BOLD);
    pango_font_description_set_absolute_size(font, size * PANGO_SCALE);
    pango_layout_set_font_description(layout, font);
    pango_font_description_free(font);
    PangoRectangle ink;
    pango_layout_get_pixel_extents(layout, &ink, NULL);
    cairo_rel_move_to(cr, -(ink.x + ink.width / 2.0), -(ink.y + ink.height / 2.0));
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
}

/* The ring that empties as the cooldown runs, the seconds inside it, and for
   the first moment the swear word flying apart into symbols. */
static gboolean hero_draw(GtkWidget *area, cairo_t *cr, gpointer data)
{
    Intervention *self = data;
    double scale = 1;
    for (int index = 0; index < self->count; index++)
        if (self->heroes[index] == area)
            scale = self->scales[index];
    double now = mute_monotonic(), elapsed = now - self->start, remaining = self->deadline - now;
    remaining = remaining > 0 ? remaining : 0;
    double fraction = remaining / self->duration;
    fraction = fraction > 1 ? 1 : fraction;
    double cx = gtk_widget_get_allocated_width(area) / 2.0, cy = gtk_widget_get_allocated_height(area) / 2.0;
    double radius = 104 * scale, stroke = 11 * scale;
    int heat = self->strikes < 1 ? 0 : self->strikes > 4 ? 3 : self->strikes - 1;
    const double *accent = COOLDOWN_ACCENTS[heat];

    /* A glow that swells and sinks like a slow breath. */
    double breath = self->animated ? 0.5 - 0.5 * cos(2 * G_PI * elapsed / BREATH_SECONDS) : 0.5;
    double glow = radius * (1.28 + 0.2 * breath);
    cairo_pattern_t *halo = cairo_pattern_create_radial(cx, cy, radius * 0.4, cx, cy, glow);
    cairo_pattern_add_color_stop_rgba(halo, 0, accent[0], accent[1], accent[2], 0.10 + 0.08 * breath);
    cairo_pattern_add_color_stop_rgba(halo, 1, accent[0], accent[1], accent[2], 0);
    cairo_set_source(cr, halo);
    cairo_arc(cr, cx, cy, glow, 0, 2 * G_PI);
    cairo_fill(cr);
    cairo_pattern_destroy(halo);

    if (self->animated && elapsed < BURST_SECONDS) {
        double progress = elapsed / BURST_SECONDS, travel = 1 - pow(1 - progress, 3);
        double fade = progress < 0.5 ? 1 : 1 - (progress - 0.5) / 0.5;
        /* The shock of the block, then the pieces of the word. */
        cairo_set_line_width(cr, 2 * scale);
        cairo_set_source_rgba(cr, accent[0], accent[1], accent[2], 0.4 * (1 - progress));
        cairo_arc(cr, cx, cy, radius * (1 + 0.55 * travel), 0, 2 * G_PI);
        cairo_stroke(cr);
        for (unsigned index = 0; index < BURST_GLYPHS; index++) {
            double angle = (index + 0.8 * unit_noise(index * 3 + 1)) * (2 * G_PI / BURST_GLYPHS);
            double reach = radius * (1.45 + 1.25 * unit_noise(index * 3 + 2));
            double distance = radius * 0.2 + (reach - radius * 0.2) * travel;
            const double *colour = index % 3 ? COOLDOWN_CREAM : accent;
            const char glyph[2] = {COOLDOWN_GLYPHS[index % (sizeof(COOLDOWN_GLYPHS) - 1)], '\0'};
            cairo_save(cr);
            /* A wide, flat burst: the page has more room beside the ring than above it. */
            cairo_translate(cr, cx + cos(angle) * distance, cy + sin(angle) * distance * 0.62);
            cairo_rotate(cr, (unit_noise(index * 3 + 3) - 0.5) * 2.4 * travel);
            cairo_set_source_rgba(cr, colour[0], colour[1], colour[2], 0.9 * fade);
            cairo_move_to(cr, 0, 0);
            hero_text(cr, area, glyph, (24 + 22 * unit_noise(index * 7 + 5)) * scale);
            cairo_restore(cr);
        }
    }

    /* The ring lands with a small overshoot. */
    double pop = 1;
    if (self->animated && elapsed < POP_SECONDS) {
        double back = elapsed / POP_SECONDS - 1;
        pop = 0.7 + 0.3 * (1 + 2.70158 * back * back * back + 1.70158 * back * back);
    }
    cairo_set_line_width(cr, stroke);
    cairo_set_source_rgba(cr, 1, 1, 1, 0.10);
    cairo_arc(cr, cx, cy, radius * pop, 0, 2 * G_PI);
    cairo_stroke(cr);
    if (fraction > 0) {
        /* Time eats the ring clockwise from twelve o'clock. */
        double from = -G_PI / 2 + 2 * G_PI * (1 - fraction), to = 1.5 * G_PI;
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_set_line_width(cr, stroke * 2.4);
        cairo_set_source_rgba(cr, accent[0], accent[1], accent[2], 0.16);
        cairo_arc(cr, cx, cy, radius * pop, from, to);
        cairo_stroke(cr);
        cairo_set_line_width(cr, stroke);
        cairo_set_source_rgb(cr, accent[0], accent[1], accent[2]);
        cairo_arc(cr, cx, cy, radius * pop, from, to);
        cairo_stroke(cr);
    }

    /* Each new second lands a little larger than it stays. */
    long count = (long)ceil(remaining);
    double since = count - remaining, pulse = 1;
    if (self->animated && since < 0.3)
        pulse = 1 + 0.14 * (1 - since / 0.3) * (1 - since / 0.3);
    gchar *number = g_strdup_printf("%ld", count);
    cairo_set_source_rgb(cr, COOLDOWN_CREAM[0], COOLDOWN_CREAM[1], COOLDOWN_CREAM[2]);
    cairo_move_to(cr, cx, cy);
    hero_text(cr, area, number, 80 * scale * pop * pulse);
    g_free(number);
    return FALSE;
}

/* The texts arrive a moment after the ring. */
static void intervention_fade(Intervention *self)
{
    double shown = self->animated ? (mute_monotonic() - self->start - FADE_DELAY) / FADE_SECONDS : 1;
    shown = shown < 0 ? 0 : shown > 1 ? 1 : shown;
    for (int index = 0; index < self->count; index++)
        gtk_widget_set_opacity(self->texts[index], shown);
}

static gboolean hero_frame(GtkWidget *area, GdkFrameClock *clock, gpointer data)
{
    (void)clock;
    intervention_fade(data);
    gtk_widget_queue_draw(area);
    return G_SOURCE_CONTINUE;
}

static void intervention_close(Intervention *self)
{
    if (self->closed)
        return;
    self->closed = TRUE;
    if (self->timer)
        g_source_remove(self->timer);
    self->timer = 0;
    if (self->seat)
        gdk_seat_ungrab(self->seat);
    self->seat = NULL;
    for (int index = 0; index < self->count; index++)
        gtk_widget_destroy(self->surfaces[index]);
    gtk_main_quit();
}

static gboolean intervention_tick(gpointer data)
{
    Intervention *self = data;
    double remaining = self->deadline - mute_monotonic();
    mute_settings settings;
    mute_settings_load(&settings);
    gboolean over = remaining <= 0 || !settings.enabled || settings.paused_until > mute_wall_clock();
    mute_settings_free(&settings);
    if (over) {
        self->timer = 0;
        intervention_close(self);
        return G_SOURCE_REMOVE;
    }
    countdown_text(self, remaining);
    /* With animations switched off nothing else redraws the ring. */
    if (!self->animated)
        for (int index = 0; index < self->count; index++)
            gtk_widget_queue_draw(self->heroes[index]);
    return G_SOURCE_CONTINUE;
}

/* No key dismisses the cooldown: it ends at its deadline. */
static gboolean intervention_key(GtkWidget *widget, GdkEventKey *event, gpointer data)
{
    (void)widget;
    (void)event;
    (void)data;
    return TRUE;
}

static gboolean intervention_mapped(GtkWidget *widget, GdkEvent *event, gpointer data)
{
    (void)event;
    Intervention *self = data;
    GdkDisplay *display = gdk_display_get_default();
    /* Wayland reserves global input control for the compositor. The GNOME
       extension implements that path; this fallback makes no global claim. */
    if (!self->seat && strstr(G_OBJECT_TYPE_NAME(display), "X11")) {
        GdkSeat *seat = gdk_display_get_default_seat(display);
        if (gdk_seat_grab(seat, gtk_widget_get_window(widget), GDK_SEAT_CAPABILITY_ALL_POINTING | GDK_SEAT_CAPABILITY_KEYBOARD,
                          FALSE, NULL, NULL, NULL, NULL) == GDK_GRAB_SUCCESS)
            self->seat = seat;
    }
    return FALSE;
}

static gboolean refuse_close(GtkWidget *widget, GdkEvent *event, gpointer data)
{
    (void)widget;
    (void)event;
    (void)data;
    return TRUE;
}

/* A centred text of the cooldown page. Its size follows the monitor, which a
   style sheet shared by every monitor could not do. */
static GtkWidget *page_label(const char *text, double size, gboolean bold, double spacing, const double *colour)
{
    GtkWidget *label = gtk_label_new(text);
    PangoAttrList *attributes = pango_attr_list_new();
    pango_attr_list_insert(attributes, pango_attr_size_new_absolute((int)(size * PANGO_SCALE)));
    if (colour)
        pango_attr_list_insert(attributes, pango_attr_foreground_new((guint16)(colour[0] * 65535), (guint16)(colour[1] * 65535),
                                                                     (guint16)(colour[2] * 65535)));
    if (bold)
        pango_attr_list_insert(attributes, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    if (spacing > 0)
        pango_attr_list_insert(attributes, pango_attr_letter_spacing_new((int)(spacing * PANGO_SCALE)));
    gtk_label_set_attributes(GTK_LABEL(label), attributes);
    pango_attr_list_unref(attributes);
    gtk_label_set_justify(GTK_LABEL(label), GTK_JUSTIFY_CENTER);
    return label;
}

/* One counter of the tally: the number over what it counts. The grid keeps
   each row on one baseline whatever fonts the texts fall back to. */
static void tally_item(GtkWidget *grid, int column, long value, const char *caption, double scale, const double *colour)
{
    gchar *number = g_strdup_printf("%ld", value);
    GtkWidget *count = page_label(number, 30 * scale, TRUE, 0, colour);
    g_free(number);
    GtkWidget *name = page_label(caption, 11 * scale, TRUE, 1.4 * scale, NULL);
    gtk_style_context_add_class(gtk_widget_get_style_context(name), "muted");
    gtk_widget_set_valign(count, GTK_ALIGN_BASELINE);
    gtk_widget_set_valign(name, GTK_ALIGN_BASELINE);
    gtk_grid_attach(GTK_GRID(grid), count, column, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), name, column, 1, 1, 1);
}

static Intervention *intervention_new(double seconds, int strikes)
{
    Intervention *self = g_new0(Intervention, 1);
    seconds = seconds < 0 ? 0 : seconds > 60 ? 60 : seconds;
    GdkDisplay *display = gdk_display_get_default();
    mute_settings settings;
    mute_settings_load(&settings);
    if (settings.beep)
        gdk_display_beep(display);
    self->strikes = strikes < 1 ? 1 : strikes;
    gboolean longer = seconds > settings.cooldown_seconds;
    /* The counters, where they are kept: the reaction behind this page is already in them. */
    mute_stats_summary summary = {0};
    if (settings.track_stats)
        mute_stats_summary_for(mute_day_today(), &summary);
    mute_settings_free(&settings);
    self->tallied = summary.since[0] != '\0';
    self->tally[0] = summary.today;
    self->tally[1] = summary.week;
    self->tally[2] = summary.best_clean_days;
    gsize pick = self->tallied ? (gsize)summary.total : (gsize)(g_get_monotonic_time() / 1000);
    const char *line = COOLDOWN_LINES[pick % G_N_ELEMENTS(COOLDOWN_LINES)];
    gchar *strike = self->strikes > 1 ? g_strdup_printf("STRIKE %d%s", self->strikes, longer ? "  ·  LONGER WAIT" : "") : NULL;
    g_object_get(gtk_settings_get_default(), "gtk-enable-animations", &self->animated, NULL);
    self->start = mute_monotonic();
    self->deadline = self->start + seconds;
    self->duration = seconds > 0.001 ? seconds : 0.001;
    int monitors = gdk_display_get_n_monitors(display);
    self->count = monitors < 1 ? 1 : monitors > MAX_SURFACES ? MAX_SURFACES : monitors;
    for (int index = 0; index < self->count; index++) {
        GtkWidget *surface = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        self->surfaces[index] = surface;
        gtk_window_set_title(GTK_WINDOW(surface), "Watch your language.");
        gtk_window_set_decorated(GTK_WINDOW(surface), FALSE);
        gtk_window_set_resizable(GTK_WINDOW(surface), FALSE);
        gtk_window_set_keep_above(GTK_WINDOW(surface), TRUE);
        gtk_window_set_skip_taskbar_hint(GTK_WINDOW(surface), TRUE);
        gtk_window_set_skip_pager_hint(GTK_WINDOW(surface), TRUE);
        GtkStyleContext *style = gtk_widget_get_style_context(surface);
        gtk_style_context_add_class(style, "cooldown-screen");
        g_signal_connect(surface, "delete-event", G_CALLBACK(refuse_close), NULL);
        g_signal_connect(surface, "key-press-event", G_CALLBACK(intervention_key), self);
        double scale = 1;
        GdkMonitor *monitor = gdk_display_get_monitor(display, index);
        if (monitor) {
            GdkRectangle geometry;
            gdk_monitor_get_geometry(monitor, &geometry);
            gtk_window_set_default_size(GTK_WINDOW(surface), geometry.width, geometry.height);
            gtk_window_move(GTK_WINDOW(surface), geometry.x, geometry.y);
            gtk_window_fullscreen_on_monitor(GTK_WINDOW(surface), gdk_screen_get_default(), index);
            /* Drawn for a monitor 900 pixels tall, and scaled to the others within reason. */
            scale = geometry.height / 900.0;
            scale = scale < 0.75 ? 0.75 : scale > 1.6 ? 1.6 : scale;
        }
        self->scales[index] = scale;
        GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_container_add(GTK_CONTAINER(surface), outer);
        GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_halign(content, GTK_ALIGN_CENTER);
        gtk_widget_set_valign(content, GTK_ALIGN_CENTER);
        gtk_widget_set_margin_start(content, 32);
        gtk_widget_set_margin_end(content, 32);
        gtk_box_pack_start(GTK_BOX(outer), content, TRUE, TRUE, 0);

        GtkWidget *hero = gtk_drawing_area_new();
        self->heroes[index] = hero;
        gtk_widget_set_size_request(hero, (int)(700 * scale), (int)(350 * scale));
        gtk_widget_set_halign(hero, GTK_ALIGN_CENTER);
        g_signal_connect(hero, "draw", G_CALLBACK(hero_draw), self);
        if (self->animated)
            gtk_widget_add_tick_callback(hero, hero_frame, self, NULL);
        gtk_box_pack_start(GTK_BOX(content), hero, FALSE, FALSE, 0);

        GtkWidget *texts = gtk_box_new(GTK_ORIENTATION_VERTICAL, (int)(14 * scale));
        self->texts[index] = texts;
        gtk_box_pack_start(GTK_BOX(content), texts, FALSE, FALSE, 0);
        if (strike) {
            GtkWidget *label = page_label(strike, 12 * scale, TRUE, 1.4 * scale, NULL);
            gchar *heat = g_strdup_printf("heat-%d", self->strikes > 4 ? 4 : self->strikes);
            gtk_style_context_add_class(gtk_widget_get_style_context(label), "strike");
            gtk_style_context_add_class(gtk_widget_get_style_context(label), heat);
            g_free(heat);
            gtk_widget_set_halign(label, GTK_ALIGN_CENTER);
            gtk_box_pack_start(GTK_BOX(texts), label, FALSE, FALSE, 0);
            if (!index)
                self->strike = label;
        }
        gtk_box_pack_start(GTK_BOX(texts), page_label("Watch your language.", 46 * scale, TRUE, 0, NULL), FALSE, FALSE, 0);
        GtkWidget *said = page_label(line, 19 * scale, FALSE, 0, NULL);
        gtk_label_set_line_wrap(GTK_LABEL(said), TRUE);
        if (!index)
            self->line = said;
        gtk_box_pack_start(GTK_BOX(texts), said, FALSE, FALSE, 0);
        self->countdowns[index] = page_label("", 15 * scale, FALSE, 0, NULL);
        gtk_style_context_add_class(gtk_widget_get_style_context(self->countdowns[index]), "muted");
        gtk_box_pack_start(GTK_BOX(texts), self->countdowns[index], FALSE, FALSE, 0);
        if (self->tallied) {
            GtkWidget *tally = gtk_grid_new();
            gtk_grid_set_column_spacing(GTK_GRID(tally), (guint)(52 * scale));
            gtk_grid_set_row_spacing(GTK_GRID(tally), (guint)(4 * scale));
            gtk_widget_set_halign(tally, GTK_ALIGN_CENTER);
            gtk_widget_set_margin_top(tally, (int)(30 * scale));
            /* The number that just grew wears the colour of the ring. */
            tally_item(tally, 0, self->tally[0], "TODAY", scale, COOLDOWN_ACCENTS[self->strikes > 4 ? 3 : self->strikes - 1]);
            tally_item(tally, 1, self->tally[1], "LAST 7 DAYS", scale, NULL);
            tally_item(tally, 2, self->tally[2], "CLEAN-DAY RECORD", scale, NULL);
            gtk_box_pack_start(GTK_BOX(texts), tally, FALSE, FALSE, 0);
        }
    }
    g_free(strike);
    g_signal_connect(self->surfaces[0], "map-event", G_CALLBACK(intervention_mapped), self);
    countdown_text(self, seconds);
    intervention_fade(self);
    self->timer = g_timeout_add(200, intervention_tick, self);
    return self;
}

/* ---- the program ---- */

/* Connect to the display and load the style. Nonzero where there is no display. */
static int prepare_toolkit(void)
{
    if (!gtk_init_check(NULL, NULL)) {
        fputs("Mute: no graphical session is available.\n", stderr);
        return 1;
    }
    g_set_prgname("mute-profanity");
    g_set_application_name("Тише / Mute");
    GtkCssProvider *style = gtk_css_provider_new();
    gtk_css_provider_load_from_data(style, STYLE, -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(style),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(style);
    gchar *root = mute_install_root();
    gchar *icon = root ? g_build_filename(root, "assets", "mute-profanity.svg", NULL) : NULL;
    if (icon && g_file_test(icon, G_FILE_TEST_IS_REGULAR))
        gtk_window_set_default_icon_from_file(icon, NULL);
    g_free(icon);
    g_free(root);
    return 0;
}

static Preferences *show_preferences(gboolean playground)
{
    Preferences *preferences = preferences_new(playground);
    gtk_widget_show_all(preferences->window);
    return preferences;
}

static Intervention *show_intervention(double seconds, int strikes)
{
    Intervention *intervention = intervention_new(seconds, strikes);
    for (int index = 0; index < intervention->count; index++)
        gtk_widget_show_all(intervention->surfaces[index]);
    return intervention;
}

#ifndef MUTE_SETTINGS_NO_MAIN
typedef struct {
    gboolean playground, intervention;
    double seconds;
    int strikes;
} launch_options;

/* 0 to go on, otherwise the exit status plus one. */
static int parse_arguments(int argc, char **argv, launch_options *options)
{
    memset(options, 0, sizeof(*options));
    for (int index = 1; index < argc; index++) {
        const char *argument = argv[index];
        if (!strcmp(argument, "--version")) {
            printf("Mute %s\n", MUTE_VERSION);
            return 1;
        } else if (!strcmp(argument, "-h") || !strcmp(argument, "--help")) {
            puts("usage: mute-settings [--playground] [--intervention SECONDS [--strike NUMBER]]\n\n"
                 "Mute settings window.\n\n"
                 "  --playground            open with the word check unfolded\n"
                 "  --intervention SECONDS  show the cooldown screen for that long\n"
                 "  --strike NUMBER         which reaction of a quick run it answers, from 1");
            return 1;
        } else if (!strcmp(argument, "--settings")) {
            continue;
        } else if (!strcmp(argument, "--playground")) {
            options->playground = TRUE;
        } else if (!strcmp(argument, "--intervention") && index + 1 < argc) {
            char *end = NULL;
            options->seconds = g_ascii_strtod(argv[++index], &end);
            if (end == argv[index] || *end || !isfinite(options->seconds)) {
                fputs("mute-settings: SECONDS must be a finite number\n", stderr);
                return 3;
            }
            options->intervention = TRUE;
        } else if (!strcmp(argument, "--strike") && index + 1 < argc) {
            char *end = NULL;
            gint64 strikes = g_ascii_strtoll(argv[++index], &end, 10);
            if (end == argv[index] || *end || strikes < 1 || strikes > 1000) {
                fputs("mute-settings: NUMBER must be a whole number from 1\n", stderr);
                return 3;
            }
            options->strikes = (int)strikes;
        } else {
            fprintf(stderr, "mute-settings: unrecognized argument: %s\n", argument);
            return 3;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    launch_options options;
    int stop = parse_arguments(argc, argv, &options);
    if (stop)
        return stop - 1;
    int status = prepare_toolkit();
    if (status)
        return status;
    if (options.intervention)
        show_intervention(options.seconds, options.strikes);
    else
        show_preferences(options.playground);
    gtk_main();
    return 0;
}
#endif
