#define _POSIX_C_SOURCE 200809L

#include "commands.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "config.h"
#include "files.h"
#include "matcher.h"
#include "stats.h"
#include "texts.h"
#include "unicode.h"
#include "wordlists.h"
#include "words.h"

void mute_command_io_free(mute_command_io *io)
{
    mute_buffer_free(&io->out);
    mute_buffer_free(&io->err);
}

void mute_clock_text(double moment, char text[6])
{
    time_t seconds = (time_t)moment;
    struct tm local;
    text[0] = '\0';
#ifdef _WIN32
    if (!localtime_s(&local, &seconds))
#else
    if (localtime_r(&seconds, &local))
#endif
        snprintf(text, 6, "%02u:%02u", (unsigned)local.tm_hour % 24u, (unsigned)local.tm_min % 60u);
}

static const char *const SHARED[] = {"pause", "resume", "check", "allow", "block", "forget", "words", "stats"};

bool mute_command_shared(const char *command)
{
    for (size_t index = 0; index < sizeof(SHARED) / sizeof(SHARED[0]); index++)
        if (!strcmp(command, SHARED[index]))
            return true;
    return false;
}

bool mute_command_takes_words(const char *command)
{
    return !strcmp(command, "pause") || !strcmp(command, "check") || !strcmp(command, "allow")
           || !strcmp(command, "block") || !strcmp(command, "forget");
}

static bool save(mute_command_io *io, const mute_settings *settings)
{
    errno = 0;
    if (mute_settings_save(settings)) {
        io->changed = true;
        return true;
    }
#ifdef _WIN32
    mute_buffer_text(&io->err, "Could not save the settings.\n");
#else
    mute_buffer_format(&io->err, "Could not save the settings: %s\n", strerror(errno));
#endif
    return false;
}

static int command_pause(mute_command_io *io, int count, char **arguments)
{
    mute_settings settings;
    mute_settings_load(&settings);
    long minutes = settings.pause_minutes;
    if (count) {
        char *end = NULL;
        errno = 0;
        minutes = strtol(arguments[0], &end, 10);
        if (count > 1 || errno || !*arguments[0] || *end || minutes < 1 || minutes > 1440) {
            mute_buffer_format(&io->err, "Usage: %s pause [MINUTES], from 1 to 1440.\n", io->program);
            mute_settings_free(&settings);
            return 2;
        }
    }
    settings.paused_until = mute_wall_clock() + (double)minutes * 60;
    bool saved = save(io, &settings);
    mute_settings_free(&settings);
    if (!saved)
        return 1;
    mute_buffer_format(&io->out, "Profanity filter: paused for %ld %s\n", minutes, minutes == 1 ? "minute" : "minutes");
    return 0;
}

static int command_resume(mute_command_io *io)
{
    mute_settings settings;
    mute_settings_load(&settings);
    settings.paused_until = 0;
    bool saved = save(io, &settings);
    if (saved)
        mute_buffer_text(&io->out, settings.enabled ? "Profanity filter: pause ended\n"
                                                    : "Profanity filter: pause ended; the filter itself is off\n");
    mute_settings_free(&settings);
    return saved ? 0 : 1;
}

static bool blank(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

/* Say what the current rules would do with a word. Nothing is saved. */
static int command_check(mute_command_io *io, int count, char **arguments)
{
    mute_buffer joined = {0};
    for (int index = 0; index < count; index++) {
        if (index)
            mute_buffer_text(&joined, " ");
        mute_buffer_text(&joined, arguments[index]);
    }
    const char *word = joined.data ? joined.data : "";
    size_t length = joined.length;
    while (length && blank(word[length - 1]))
        length--;
    while (length && blank(*word)) {
        word++;
        length--;
    }
    if (!length || !mute_utf8_valid(word, length)) {
        mute_buffer_format(&io->err, "Usage: %s check WORD\n", io->program);
        mute_buffer_free(&joined);
        return 2;
    }
    mute_settings settings;
    mute_settings_load(&settings);
    char *directory = mute_wordlist_dir();
    mute_wordlists *lists = mute_wordlists_new(directory);
    mute_wordlists_reload(lists);
    mute_matcher *matcher = mute_matcher_new(&settings, lists);
    mute_text text = {0};
    mute_utf8_decode(word, length, &text);
    mute_verdict verdict = mute_judge(matcher, &settings, text.data, text.length);
    int status = 0;
    if (!verdict.match) {
        mute_buffer_text(&io->out, "Allowed.\n");
    } else {
        char *rule = mute_tr_rule(MUTE_LANGUAGE_EN, verdict.match);
        mute_buffer_format(&io->out, "Blocked %s (%s).\n", verdict.immediate ? "immediately" : "when the word ends", rule);
        free(rule);
        status = 1;
    }
    mute_text_free(&text);
    mute_matcher_free(matcher);
    mute_wordlists_free(lists);
    free(directory);
    mute_settings_free(&settings);
    mute_buffer_free(&joined);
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

/* The saved words that are not among `words`, followed by `words` when `add`
   is set. The list borrows every word; only the list itself is freed. */
static const char **edited_list(char **saved, size_t saved_count, char **words, size_t word_count, bool add,
                                size_t *count)
{
    const char **result = mute_alloc((saved_count + word_count + 1) * sizeof(char *));
    *count = 0;
    for (size_t index = 0; index < saved_count; index++) {
        char *key = folded(saved[index]);
        bool named = false;
        for (size_t word = 0; word < word_count && !named; word++)
            named = !strcmp(key, words[word]);
        free(key);
        if (!named)
            result[(*count)++] = saved[index];
    }
    for (size_t word = 0; add && word < word_count; word++)
        result[(*count)++] = words[word];
    return result;
}

static void list_words(mute_buffer *out, const char *title, char **words, size_t count, const char *empty)
{
    mute_buffer_text(out, title);
    for (size_t index = 0; index < count; index++) {
        if (index)
            mute_buffer_text(out, ", ");
        mute_buffer_text(out, words[index]);
    }
    mute_buffer_text(out, count ? "\n" : empty);
}

/* allow, block or forget words in the two personal lists. */
static int command_edit_words(mute_command_io *io, const char *action, int count, char **arguments)
{
    for (int index = 0; index < count; index++)
        if (!mute_utf8_valid(arguments[index], strlen(arguments[index])))
            count = 0;
    bool allow = !strcmp(action, "allow"), block = !strcmp(action, "block");
    char **words = NULL;
    size_t word_count = 0;
    mute_word_issue issue = mute_words_clean((const char *const *)arguments, (size_t)count, !allow, &words, &word_count);
    if (issue != MUTE_WORD_OK) {
        mute_buffer_format(&io->err, "%s Usage: %s %s WORD...\n", mute_tr(MUTE_LANGUAGE_EN, mute_tr_word_issue(issue)),
                           io->program, action);
        return 2;
    }
    if (!word_count) {
        mute_buffer_format(&io->err, "Usage: %s %s WORD...\n", io->program, action);
        mute_words_free(words, word_count);
        return 2;
    }
    mute_settings settings;
    mute_settings_load(&settings);
    size_t allowed_count, blocked_count;
    const char **allowed = edited_list(settings.allow_words, settings.allow_count, words, word_count, allow, &allowed_count);
    const char **blocked = edited_list(settings.extra_words, settings.extra_count, words, word_count, block, &blocked_count);
    int status = 0;
    if (allowed_count > MUTE_MAX_WORDS || blocked_count > MUTE_MAX_WORDS) {
        mute_buffer_format(&io->err, "%s\n", mute_tr(MUTE_LANGUAGE_EN, MUTE_T_WORD_TOO_MANY));
        status = 1;
    } else {
        mute_settings updated;
        mute_settings_copy(&updated, &settings);
        mute_settings_set_words(&updated.allow_words, &updated.allow_count, allowed, allowed_count);
        mute_settings_set_words(&updated.extra_words, &updated.extra_count, blocked, blocked_count);
        if (save(io, &updated))
            list_words(&io->out, allow ? "Allowed: " : block ? "Blocked: " : "Removed from both lists: ", words,
                       word_count, "\n");
        else
            status = 1;
        mute_settings_free(&updated);
    }
    free(allowed);
    free(blocked);
    mute_settings_free(&settings);
    mute_words_free(words, word_count);
    return status;
}

static int command_words(mute_command_io *io)
{
    mute_settings settings;
    mute_settings_load(&settings);
    list_words(&io->out, "Allowed words: ", settings.allow_words, settings.allow_count, "none\n");
    list_words(&io->out, "Blocked words: ", settings.extra_words, settings.extra_count, "none\n");
    mute_settings_free(&settings);
    return 0;
}

static int command_stats(mute_command_io *io, bool reset)
{
    mute_settings settings;
    mute_settings_load(&settings);
    bool counting = settings.track_stats;
    mute_settings_free(&settings);
    if (reset) {
        mute_stats_reset(counting, mute_day_today());
        mute_buffer_text(&io->out, "Counters were reset.\n");
        return 0;
    }
    if (!counting)
        mute_buffer_text(&io->out, "Counting is turned off in Settings.\n");
    mute_stats_summary summary;
    mute_stats_summary_for(mute_day_today(), &summary);
    if (!summary.since[0]) {
        mute_buffer_text(&io->out, "No reactions have been counted yet.\n");
        return 0;
    }
    mute_buffer_format(&io->out, "Reactions today: %ld\nLast 7 days: %ld\nTotal since %s: %ld\n", summary.today,
                       summary.week, summary.since, summary.total);
    mute_buffer_format(&io->out, "Days without a reaction: %ld\nLongest clean run: %ld %s\n", summary.clean_days,
                       summary.best_clean_days, summary.best_clean_days == 1 ? "day" : "days");
    return 0;
}

int mute_command_run(mute_command_io *io, const char *command, int count, char **arguments, bool reset)
{
    if (!strcmp(command, "pause"))
        return command_pause(io, count, arguments);
    if (!strcmp(command, "resume"))
        return command_resume(io);
    if (!strcmp(command, "check"))
        return command_check(io, count, arguments);
    if (!strcmp(command, "words"))
        return command_words(io);
    if (!strcmp(command, "stats"))
        return command_stats(io, reset);
    return command_edit_words(io, command, count, arguments);
}
