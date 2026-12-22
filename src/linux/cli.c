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
        char until[16] = "";
        time_t moment = (time_t)paused_until;
        struct tm local;
        if (localtime_r(&moment, &local))
            strftime(until, sizeof(until), "%H:%M", &local);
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

static int command_pause(int count, char **arguments)
{
    mute_settings settings;
    mute_settings_load(&settings);
    long minutes = settings.pause_minutes;
    if (count) {
        char *end = NULL;
        errno = 0;
        minutes = strtol(arguments[0], &end, 10);
        if (count > 1 || errno || !*arguments[0] || *end || minutes < 1 || minutes > 1440) {
            fputs("Usage: profanity pause [MINUTES], from 1 to 1440.\n", stderr);
            mute_settings_free(&settings);
            return 2;
        }
    }
    settings.paused_until = mute_wall_clock() + (double)minutes * 60;
    int status = 0;
    save_or_warn(&settings, &status);
    mute_settings_free(&settings);
    if (status)
        return status;
    mute_modal_hide();
    printf("Profanity filter: paused for %ld %s\n", minutes, minutes == 1 ? "minute" : "minutes");
    return 0;
}

static int command_resume(void)
{
    mute_settings settings;
    mute_settings_load(&settings);
    settings.paused_until = 0;
    int status = 0;
    save_or_warn(&settings, &status);
    if (!status)
        puts(settings.enabled ? "Profanity filter: pause ended" : "Profanity filter: pause ended; the filter itself is off");
    mute_settings_free(&settings);
    return status;
}

/* ---- words ---- */

/* Say what the current rules would do with a word. Nothing is saved. */
static int command_check(int count, char **arguments)
{
    GString *joined = g_string_new(NULL);
    for (int index = 0; index < count; index++)
        g_string_append_printf(joined, "%s%s", index ? " " : "", arguments[index]);
    g_strstrip(joined->str);
    if (!*joined->str || !mute_utf8_valid(joined->str, strlen(joined->str))) {
        fputs("Usage: profanity check WORD\n", stderr);
        g_string_free(joined, TRUE);
        return 2;
    }
    mute_settings settings;
    mute_settings_load(&settings);
    char *directory = mute_wordlist_dir();
    mute_wordlists *lists = mute_wordlists_new(directory);
    mute_wordlists_reload(lists);
    mute_matcher *matcher = mute_matcher_new(&settings, lists);
    mute_text text = {0};
    mute_utf8_decode(joined->str, strlen(joined->str), &text);
    mute_verdict verdict = mute_judge(matcher, &settings, text.data, text.length);
    int status = 0;
    if (!verdict.match) {
        puts("Allowed.");
    } else {
        char *rule = mute_tr_rule(MUTE_LANGUAGE_EN, verdict.match);
        printf("Blocked %s (%s).\n", verdict.immediate ? "immediately" : "when the word ends", rule);
        free(rule);
        status = 1;
    }
    mute_text_free(&text);
    mute_matcher_free(matcher);
    mute_wordlists_free(lists);
    free(directory);
    mute_settings_free(&settings);
    g_string_free(joined, TRUE);
    return status;
}

/* The case-folded form by which a saved word is compared. Allocated. */
static char *folded(const char *word)
{
    mute_text decoded = {0}, lowered = {0};
    mute_utf8_decode(word, strlen(word), &decoded);
    mute_casefold(decoded.data, decoded.length, &lowered);
    char *result = mute_utf8_string(lowered.data, lowered.length);
    mute_text_free(&decoded);
    mute_text_free(&lowered);
    return result;
}

/* The saved words that are not among `words`, followed by `words` when `add` is set. */
static GPtrArray *edited_list(char **saved, size_t saved_count, char **words, size_t word_count, bool add)
{
    GPtrArray *result = g_ptr_array_new();
    for (size_t index = 0; index < saved_count; index++) {
        char *key = folded(saved[index]);
        bool named = false;
        for (size_t word = 0; word < word_count && !named; word++)
            named = !strcmp(key, words[word]);
        free(key);
        if (!named)
            g_ptr_array_add(result, saved[index]);
    }
    for (size_t word = 0; add && word < word_count; word++)
        g_ptr_array_add(result, words[word]);
    return result;
}

/* allow, block or forget words in the two personal lists. */
static int command_edit_words(const char *action, int count, char **arguments)
{
    for (int index = 0; index < count; index++)
        if (!mute_utf8_valid(arguments[index], strlen(arguments[index])))
            count = 0;
    bool allow = !strcmp(action, "allow"), block = !strcmp(action, "block");
    char **words = NULL;
    size_t word_count = 0;
    mute_word_issue issue = mute_words_clean((const char *const *)arguments, (size_t)count, !allow, &words, &word_count);
    if (issue != MUTE_WORD_OK) {
        fprintf(stderr, "%s Usage: profanity %s WORD...\n", mute_tr(MUTE_LANGUAGE_EN, mute_tr_word_issue(issue)), action);
        return 2;
    }
    if (!word_count) {
        fprintf(stderr, "Usage: profanity %s WORD...\n", action);
        mute_words_free(words, word_count);
        return 2;
    }
    mute_settings settings;
    mute_settings_load(&settings);
    GPtrArray *allowed = edited_list(settings.allow_words, settings.allow_count, words, word_count, allow);
    GPtrArray *blocked = edited_list(settings.extra_words, settings.extra_count, words, word_count, block);
    int status = 0;
    if (allowed->len > MUTE_MAX_WORDS || blocked->len > MUTE_MAX_WORDS) {
        fprintf(stderr, "%s\n", mute_tr(MUTE_LANGUAGE_EN, MUTE_T_WORD_TOO_MANY));
        status = 1;
    } else {
        mute_settings updated;
        mute_settings_copy(&updated, &settings);
        mute_settings_set_words(&updated.allow_words, &updated.allow_count, (const char *const *)allowed->pdata, allowed->len);
        mute_settings_set_words(&updated.extra_words, &updated.extra_count, (const char *const *)blocked->pdata, blocked->len);
        save_or_warn(&updated, &status);
        mute_settings_free(&updated);
        if (!status) {
            printf("%s", allow ? "Allowed: " : block ? "Blocked: " : "Removed from both lists: ");
            for (size_t index = 0; index < word_count; index++)
                printf("%s%s", index ? ", " : "", words[index]);
            putchar('\n');
        }
    }
    g_ptr_array_free(allowed, TRUE);
    g_ptr_array_free(blocked, TRUE);
    mute_settings_free(&settings);
    mute_words_free(words, word_count);
    return status;
}

static void print_list(const char *title, char **words, size_t count)
{
    printf("%s", title);
    for (size_t index = 0; index < count; index++)
        printf("%s%s", index ? ", " : "", words[index]);
    puts(count ? "" : "none");
}

static int command_words(void)
{
    mute_settings settings;
    mute_settings_load(&settings);
    print_list("Allowed words: ", settings.allow_words, settings.allow_count);
    print_list("Blocked words: ", settings.extra_words, settings.extra_count);
    mute_settings_free(&settings);
    return 0;
}

static int command_stats(bool reset)
{
    mute_settings settings;
    mute_settings_load(&settings);
    bool counting = settings.track_stats;
    mute_settings_free(&settings);
    if (reset) {
        mute_stats_reset(counting, mute_day_today());
        puts("Counters were reset.");
        return 0;
    }
    if (!counting)
        puts("Counting is turned off in Settings.");
    mute_stats_summary summary;
    mute_stats_summary_for(mute_day_today(), &summary);
    if (!summary.since[0]) {
        puts("No reactions have been counted yet.");
        return 0;
    }
    printf("Reactions today: %ld\n", summary.today);
    printf("Last 7 days: %ld\n", summary.week);
    printf("Total since %s: %ld\n", summary.since, summary.total);
    printf("Days without a reaction: %ld\n", summary.clean_days);
    printf("Longest clean run: %ld %s\n", summary.best_clean_days, summary.best_clean_days == 1 ? "day" : "days");
    return 0;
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
    bool takes_words = !strcmp(command, "pause") || !strcmp(command, "check") || !strcmp(command, "allow")
                       || !strcmp(command, "block") || !strcmp(command, "forget");
    if (count && !takes_words) {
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
    else if (!strcmp(command, "pause"))
        status = command_pause(count, arguments);
    else if (!strcmp(command, "resume"))
        status = command_resume();
    else if (!strcmp(command, "check"))
        status = command_check(count, arguments);
    else if (!strcmp(command, "words"))
        status = command_words();
    else if (!strcmp(command, "stats"))
        status = command_stats(reset);
    else if (!strcmp(command, "settings"))
        status = command_settings();
    else if (!strcmp(command, "doctor"))
        status = command_doctor();
    else if (!strcmp(command, "install"))
        status = mute_install();
    else if (!strcmp(command, "uninstall"))
        status = mute_uninstall();
    else
        status = command_edit_words(command, count, arguments);
    return status;
}
