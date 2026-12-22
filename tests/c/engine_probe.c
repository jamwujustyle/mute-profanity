/* The input-method engine with a window into its state, for the checks.

   This is the same engine code as build/mute-engine, built without its main
   function. It answers one-line questions on standard input so that
   tests/test_ibus_integration.py can read what the engine holds (the tracked
   word, the cooldown) while it drives a real IBus input context, and counts
   the key events it is asked about for tools/test-chrome.py. The installed
   engine has none of this. It never shows a window or calls the
   desktop: the cooldown display is switched off. */
#define MUTE_ENGINE_NO_MAIN
#include "../../src/linux/engine.c"

static GMainLoop *probe_loop;
static guint probe_keys;       /* key events the engine was asked about since the last "keys" question */
static gboolean probe_return;  /* whether Return was among them */

static gboolean probe_process_key_event(IBusEngine *engine, guint keyval, guint keycode, guint state)
{
    probe_keys++;
    if (keyval == IBUS_KEY_Return)
        probe_return = TRUE;
    return mute_engine_process_key_event(engine, keyval, keycode, state);
}

static void put_hex(GString *out, const char *bytes)
{
    for (const unsigned char *cursor = (const unsigned char *)bytes; *cursor; cursor++)
        g_string_append_printf(out, "%02x", *cursor);
}

static void describe(GString *out)
{
    g_string_append_printf(out, "{\"cooldown\": %.6f, \"strikes\": %d, \"generation\": %lu, \"engines\": [",
                           mute_cooldown_remaining(&runtime.cooldown, mute_monotonic()), runtime.cooldown.strikes,
                           runtime.generation);
    for (guint index = 0; index < runtime.engines->len; index++) {
        MuteEngine *engine = g_ptr_array_index(runtime.engines, index);
        guint purpose = 0, hints = 0;
        ibus_engine_get_content_type(IBUS_ENGINE(engine), &purpose, &hints);
        char *text = mute_utf8_string(engine->composition.text.data, engine->composition.text.length);
        g_string_append_printf(out, "%s{\"id\": %u, \"name\": \"%s\", \"text\": \"", index ? ", " : "", engine->serial,
                               ibus_engine_get_name(IBUS_ENGINE(engine)));
        put_hex(out, text);
        free(text);
        g_string_append_printf(out, "\", \"private\": %s, \"capabilities\": %u, \"erase_pending\": %s, "
                               "\"composer\": %s, \"purpose\": %u, \"hints\": %u}",
                               engine->confidential ? "true" : "false", engine->capabilities,
                               engine->erase_expected ? "true" : "false", engine->composer ? "true" : "false",
                               purpose, hints);
    }
    g_string_append(out, "]}");
}

static gboolean probe_input(GIOChannel *channel, GIOCondition condition, gpointer data)
{
    (void)data;
    gchar *line = NULL;
    if ((condition & G_IO_IN) && g_io_channel_read_line(channel, &line, NULL, NULL, NULL) == G_IO_STATUS_NORMAL) {
        g_strchomp(line);
        GString *answer = g_string_new(NULL);
        if (!strcmp(line, "state")) {
            describe(answer);
        } else if (!strcmp(line, "keys")) {
            /* How many key events arrived since this was last asked, and whether Return was one. */
            g_string_append_printf(answer, "{\"count\": %u, \"return\": %s}", probe_keys,
                                   probe_return ? "true" : "false");
            probe_keys = 0;
            probe_return = FALSE;
        } else if (!strcmp(line, "cancel")) {
            mute_cooldown_cancel(&runtime.cooldown);
            g_string_append(answer, "ok");
        } else if (!strcmp(line, "calm")) {
            mute_cooldown_init(&runtime.cooldown);
            g_string_append(answer, "ok");
        } else if (!strcmp(line, "reload")) {
            if (runtime.reload_id)
                g_source_remove(runtime.reload_id);
            runtime_reload(NULL);
            g_string_append(answer, "ok");
        } else if (g_str_has_prefix(line, "detect ")) {
            /* Whether the current rules block a word given as hexadecimal UTF-8. */
            GString *word = g_string_new(NULL);
            for (const char *cursor = line + 7; cursor[0] && cursor[1]; cursor += 2)
                g_string_append_c(word, (gchar)((g_ascii_xdigit_value(cursor[0]) << 4) | g_ascii_xdigit_value(cursor[1])));
            mute_text text = {0};
            if (mute_utf8_valid(word->str, word->len))
                mute_utf8_decode(word->str, word->len, &text);
            g_string_append(answer, mute_matcher_detect(runtime.matcher, text.data, text.length) ? "1" : "0");
            mute_text_free(&text);
            g_string_free(word, TRUE);
        } else {
            g_string_append(answer, "unknown");
        }
        g_free(line);
        puts(answer->str);
        fflush(stdout);
        g_string_free(answer, TRUE);
        return G_SOURCE_CONTINUE;
    }
    /* The checks have gone away: stop with them. */
    g_free(line);
    g_main_loop_quit(probe_loop);
    return G_SOURCE_REMOVE;
}

static void probe_ready(GMainLoop *loop)
{
    probe_loop = loop;
    /* Count the key events on their way into the engine's own handler. */
    IBusEngineClass *engine_class = IBUS_ENGINE_CLASS(g_type_class_ref(mute_engine_get_type()));
    engine_class->process_key_event = probe_process_key_event;
    GIOChannel *channel = g_io_channel_unix_new(0);
    g_io_add_watch(channel, G_IO_IN | G_IO_HUP | G_IO_ERR, probe_input, NULL);
    g_io_channel_unref(channel);
    puts("ready");
    fflush(stdout);
}

int main(void) { return engine_run(FALSE, probe_ready); }
