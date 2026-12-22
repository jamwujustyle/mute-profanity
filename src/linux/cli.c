/* The profanity command: English controls for the terminal, independent of
   the settings window. */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../core/commands.h"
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

static const char USAGE[] =
    "usage: profanity [-h] [--reset] [--version] [command]\n";

static const char HELP[] =
    "\n"
    "Mute — offline Russian/English profanity filter\n"
    "\n"
    "options:\n"
    "  -h, --help  show this help message and exit\n"
    "  --reset     with stats: delete the counters\n"
    "  --version   show program's version number and exit\n"
    "\n"
    "commands:\n"
    "  status              show whether the input guard is active (the default)\n"
    "  on, off             turn filtering on or off\n"
    "  pause [MINUTES]     pause filtering; resume ends the pause\n"
    "  check WORD          say what the current rules do with a word\n"
    "  allow WORD...       never block these words\n"
    "  block WORD...       always block these words\n"
    "  forget WORD...      remove words from both personal lists\n"
    "  words               list the allowed and blocked words\n"
    "  stats [--reset]     show or reset the reaction counters\n"
    "  settings            open Settings\n"
    "  doctor              print diagnostics\n"
    "  install, uninstall  add or remove the app for this user\n";

static int usage_error(const char *message)
{
    fprintf(stderr, "%sprofanity: error: %s\n", USAGE, message);
    return 2;
}

static void save_or_warn(const mute_settings *settings, int *status)
{
    if (!mute_settings_save(settings)) {
        fprintf(stderr, "Could not save the settings: %s\n", strerror(errno));
        *status = 1;
    }
}

/* ---- on, off, status, pause ---- */

static int command_switch(bool enabled)
{
    mute_settings settings;
    mute_settings_load(&settings);
    settings.enabled = enabled;
    settings.paused_until = 0;
    int status = 0;
    save_or_warn(&settings, &status);
    mute_settings_free(&settings);
    if (status)
        return status;
    if (!enabled)
        mute_modal_hide();
    status = enabled ? mute_desktop_enable() : mute_desktop_disable();
    if (status == 0)
        printf("Profanity filter: %s\n", enabled ? "on" : "off");
    return status;
}

static int command_status(void)
{
    mute_settings settings;
    mute_settings_load(&settings);
    bool enabled = settings.enabled;
    double paused_until = settings.paused_until;
    mute_settings_free(&settings);
    if (!enabled) {
        puts("Profanity filter: off");
        return 0;
    }
    if (paused_until > mute_wall_clock()) {
        char until[6];
        mute_clock_text(paused_until, until);
        printf("Profanity filter: paused until %s\n", until);
        return 0;
    }
    mute_desktop_status state;
    mute_desktop_inspect(&state);
    int status = 0;
    if (state.code == MUTE_DESKTOP_UNAVAILABLE) {
        puts("Profanity filter: unavailable (desktop input service is not ready)");
        status = 1;
    } else {
        puts(state.code == MUTE_DESKTOP_SOURCE_ACTIVE ? "Profanity filter: on"
                                                      : "Profanity filter: off (background input guard is not active)");
    }
    mute_desktop_status_clear(&state);
    return status;
}

/* ---- the commands every system shares ---- */

static int command_shared(const char *command, int count, char **arguments, bool reset)
{
    mute_command_io io = {.program = "profanity"};
    int status = mute_command_run(&io, command, count, arguments, reset);
    if (io.err.length)
        fputs(io.err.data, stderr);
    if (io.out.length)
        fputs(io.out.data, stdout);
    /* A pause that was just saved also ends a cooldown that is on screen. */
    if (!status && !strcmp(command, "pause"))
        mute_modal_hide();
    mute_command_io_free(&io);
    return status;
}

/* ---- settings and doctor ---- */

static int command_settings(void)
{
    char *program = mute_install_sibling(MUTE_SETTINGS_PROGRAM);
    if (program) {
        char *const arguments[] = {program, NULL};
        execv(program, arguments);
    }
    fprintf(stderr, "Mute could not open Settings: %s\n", program ? strerror(errno) : "the program folder is unknown");
    g_free(program);
    return 1;
}

static int command_doctor(void)
{
    printf("Mute %s\n", MUTE_VERSION);
    const char *session = g_getenv("XDG_SESSION_TYPE"), *desktop = g_getenv("XDG_CURRENT_DESKTOP");
    printf("Session: %s\n", session ? session : "unknown");
    printf("Desktop: %s\n", desktop ? desktop : "unknown");
    mute_install_paths paths;
    mute_install_paths_get(&paths);
    printf("component: %s\n", g_file_test(paths.component, G_FILE_TEST_IS_REGULAR) ? "present" : "missing");
    printf("dropin: %s\n", g_file_test(paths.dropin, G_FILE_TEST_IS_REGULAR) ? "present" : "missing");
    printf("desktop: %s\n", g_file_test(paths.desktop, G_FILE_TEST_IS_REGULAR) ? "present" : "missing");
    mute_install_paths_clear(&paths);
    char *settings_program = mute_install_sibling(MUTE_SETTINGS_PROGRAM);
    printf("Settings window: %s\n", settings_program && g_file_test(settings_program, G_FILE_TEST_IS_EXECUTABLE) ? "present" : "missing");
    g_free(settings_program);
    char *directory = mute_wordlist_dir();
    mute_wordlists *lists = mute_wordlists_new(directory);
    size_t errors = mute_wordlists_reload(lists);
    printf("Dictionaries: %s\n", directory);
    for (size_t index = 0; index < errors; index++)
        printf("  %s\n", mute_wordlists_error(lists, index));
    mute_wordlists_free(lists);
    free(directory);
    mute_desktop_status state;
    mute_desktop_inspect(&state);
    printf("Mute input methods: %s\n", state.engines_ready ? "loaded" : "not ready");
    printf("GNOME sources: %s\n", state.sources ? state.sources : "[]");
    printf("Current IBus method: %s\n", state.global_engine ? state.global_engine : "unavailable");
    printf("Status (%s): %s\n", mute_desktop_code_name(state.code), mute_desktop_message(&state, MUTE_LANGUAGE_EN));
    printf("Full desktop cooldown: %s\n", mute_modal_available() ? "ready" : "pending GNOME extension login");
    puts("Check typing in each application separately; configured sources alone do not confirm filtering.");
    int status = state.code == MUTE_DESKTOP_SOURCE_ACTIVE ? 0 : 1;
    mute_desktop_status_clear(&state);
    return status;
}

/* ---- the command line ---- */

int main(int argc, char **argv)
{
    static const char *const commands[] = {"status", "on", "enable", "off", "disable", "pause", "resume", "check",
                                           "allow", "block", "forget", "words", "stats", "settings", "doctor",
                                           "install", "uninstall"};
    const char *command = NULL;
    char **arguments = g_newa(char *, (gsize)argc + 1);
    int count = 0;
    bool reset = false, options = true;
    for (int index = 1; index < argc; index++) {
        const char *argument = argv[index];
        if (options && !strcmp(argument, "--")) {
            options = false;
        } else if (options && (!strcmp(argument, "-h") || !strcmp(argument, "--help"))) {
            fputs(USAGE, stdout);
            fputs(HELP, stdout);
            return 0;
        } else if (options && !strcmp(argument, "--version")) {
            printf("Mute %s\n", MUTE_VERSION);
            return 0;
        } else if (options && !strcmp(argument, "--reset")) {
            reset = true;
        } else if (options && argument[0] == '-' && argument[1]) {
            gchar *message = g_strdup_printf("unrecognized arguments: %s", argument);
            int status = usage_error(message);
            g_free(message);
            return status;
        } else if (!command) {
            command = argument;
        } else {
            arguments[count++] = argv[index];
        }
    }
    if (!command)
        command = "status";
    bool known = false;
    for (gsize index = 0; index < G_N_ELEMENTS(commands); index++)
        known = known || !strcmp(command, commands[index]);
    if (!known) {
        gchar *message = g_strdup_printf("argument command: invalid choice: '%s' (try --help)", command);
        int status = usage_error(message);
        g_free(message);
        return status;
    }
    if (count && !mute_command_takes_words(command)) {
        gchar *message = g_strdup_printf("%s takes no further arguments", command);
        int status = usage_error(message);
        g_free(message);
        return status;
    }
    if (reset && strcmp(command, "stats"))
        return usage_error("--reset belongs to the stats command");

    int status;
    if (!strcmp(command, "on") || !strcmp(command, "enable"))
        status = command_switch(true);
    else if (!strcmp(command, "off") || !strcmp(command, "disable"))
        status = command_switch(false);
    else if (!strcmp(command, "status"))
        status = command_status();
    else if (!strcmp(command, "settings"))
        status = command_settings();
    else if (!strcmp(command, "doctor"))
        status = command_doctor();
    else if (!strcmp(command, "install"))
        status = mute_install();
    else if (!strcmp(command, "uninstall"))
        status = mute_uninstall();
    else
        status = command_shared(command, count, arguments, reset);
    return status;
}
