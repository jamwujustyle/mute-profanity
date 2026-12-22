#define _POSIX_C_SOURCE 200809L

#include "stats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "files.h"
#include "json.h"
#include "unicode.h"

enum { KEEP_DAYS = 400, MAX_COUNT = 1000000000, MAX_STATS_BYTES = 256 * 1024 };

typedef struct {
    mute_day day;
    long count;
} entry;

typedef struct {
    bool present;        /* a readable file with a JSON object in it */
    bool has_started;
    mute_day started;
    long total, best_clean_days;
    entry *days;         /* sorted by day */
    size_t day_count;
} history;

/* Days since 1970-01-01 in the proleptic Gregorian calendar. */
mute_day mute_day_from(int year, int month, int day)
{
    year -= month <= 2;
    long era = (year >= 0 ? year : year - 399) / 400;
    long year_of_era = year - era * 400;
    long day_of_year = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    long day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    return era * 146097 + day_of_era - 719468;
}

static void civil(mute_day days, int *year, int *month, int *day)
{
    days += 719468;
    long era = (days >= 0 ? days : days - 146096) / 146097;
    long day_of_era = days - era * 146097;
    long year_of_era = (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) / 365;
    long day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    long shifted = (5 * day_of_year + 2) / 153;
    *day = (int)(day_of_year - (153 * shifted + 2) / 5 + 1);
    *month = (int)(shifted < 10 ? shifted + 3 : shifted - 9);
    *year = (int)(year_of_era + era * 400 + (*month <= 2));
}

mute_day mute_day_today(void)
{
    time_t now = time(NULL);
    struct tm local;
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    return mute_day_from(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
}

bool mute_day_parse(const char *text, mute_day *day)
{
    if (strlen(text) != 10 || text[4] != '-' || text[7] != '-')
        return false;
    for (int index = 0; index < 10; index++)
        if (index != 4 && index != 7 && (text[index] < '0' || text[index] > '9'))
            return false;
    int year = atoi(text), month = atoi(text + 5), number = atoi(text + 8);
    if (year < 1 || month < 1 || month > 12 || number < 1)
        return false;
    static const int lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    if (number > lengths[month - 1] + (month == 2 && leap))
        return false;
    *day = mute_day_from(year, month, number);
    return true;
}

void mute_day_format(mute_day day, char text[11])
{
    int year, month, number;
    civil(day, &year, &month, &number);
    char full[48];
    snprintf(full, sizeof(full), "%04d-%02d-%02d", year, month, number);
    memcpy(text, full, 10);
    text[10] = '\0';
}

char *mute_stats_path(void)
{
    char *directory = mute_config_dir();
    char *path = mute_path_join(directory, MUTE_STATS_FILE);
    free(directory);
    return path;
}

static long count_of(const mute_json *value)
{
    if (!value || value->type != MUTE_JSON_NUMBER || !value->integer || value->whole < 0)
        return 0;
    return value->whole > MAX_COUNT ? MAX_COUNT : (long)value->whole;
}

static int entry_order(const void *left, const void *right)
{
    mute_day a = ((const entry *)left)->day, b = ((const entry *)right)->day;
    return a < b ? -1 : a > b;
}

/* Validated counters; a missing or damaged file is an empty history. */
static void read_history(history *h)
{
    memset(h, 0, sizeof(*h));
    char *path = mute_stats_path(), *data;
    size_t length;
    mute_file_status status = mute_file_read(path, MAX_STATS_BYTES, true, &data, &length);
    free(path);
    if (status != MUTE_FILE_OK)
        return;
    mute_json *root = mute_json_parse(data, length);
    free(data);
    if (!root || root->type != MUTE_JSON_OBJECT) {
        mute_json_free(root);
        return;
    }
    h->present = true;
    const mute_json *days = mute_json_get(root, "days");
    long long sum = 0;
    if (days && days->type == MUTE_JSON_OBJECT && days->count) {
        h->days = mute_alloc(days->count * sizeof(entry));
        /* Of repeated dates the last one counts, as in a dictionary. */
        for (size_t index = days->count; index-- > 0;) {
            mute_day day;
            if (!mute_day_parse(days->keys[index], &day))
                continue;
            bool repeated = false;
            for (size_t earlier = 0; earlier < h->day_count && !repeated; earlier++)
                repeated = h->days[earlier].day == day;
            long count = count_of(days->items[index]);
            if (repeated || !count)
                continue;
            h->days[h->day_count++] = (entry){day, count};
            sum += count;
        }
        qsort(h->days, h->day_count, sizeof(entry), entry_order);
    }
    const mute_json *started = mute_json_get(root, "started");
    h->has_started = started && started->type == MUTE_JSON_STRING && mute_day_parse(started->string, &h->started);
    h->total = count_of(mute_json_get(root, "total"));
    if (sum > h->total)
        h->total = sum > MAX_COUNT ? MAX_COUNT : (long)sum;
    h->best_clean_days = count_of(mute_json_get(root, "best_clean_days"));
    mute_json_free(root);
}

static bool write_history(const history *h)
{
    mute_buffer out = {0};
    char text[11];
    mute_buffer_format(&out, "{\n  \"best_clean_days\": %ld,\n  \"days\": {", h->best_clean_days);
    for (size_t index = 0; index < h->day_count; index++) {
        mute_day_format(h->days[index].day, text);
        mute_buffer_format(&out, "%s\n    \"%s\": %ld", index ? "," : "", text, h->days[index].count);
    }
    mute_buffer_text(&out, h->day_count ? "\n  },\n" : "},\n");
    if (h->has_started) {
        mute_day_format(h->started, text);
        mute_buffer_format(&out, "  \"started\": \"%s\",\n", text);
    } else {
        mute_buffer_text(&out, "  \"started\": null,\n");
    }
    mute_buffer_format(&out, "  \"total\": %ld\n}\n", h->total);
    char *path = mute_stats_path();
    bool written = mute_file_write(path, MUTE_STATS_TEMPORARY, out.data, out.length);
    free(path);
    mute_buffer_free(&out);
    return written;
}

bool mute_stats_record(mute_day today)
{
    history h;
    read_history(&h);
    mute_day started = h.has_started ? h.started : today;
    size_t slot = 0;
    bool counted_today = false;
    for (; slot < h.day_count; slot++)
        if (h.days[slot].day >= today) {
            counted_today = h.days[slot].day == today;
            break;
        }
    if (!counted_today) {
        /* The clean run that this reaction ends, measured like clean_days. */
        mute_day previous = slot ? h.days[slot - 1].day : started;
        long run = today - previous;
        if (run > h.best_clean_days)
            h.best_clean_days = run;
        h.days = mute_realloc(h.days, (h.day_count + 1) * sizeof(entry));
        memmove(h.days + slot + 1, h.days + slot, (h.day_count - slot) * sizeof(entry));
        h.days[slot] = (entry){today, 0};
        h.day_count++;
    }
    if (h.days[slot].count < MAX_COUNT)
        h.days[slot].count++;
    size_t kept = 0;
    for (size_t index = 0; index < h.day_count; index++)
        if (h.days[index].day >= today - KEEP_DAYS)
            h.days[kept++] = h.days[index];
    h.day_count = kept;
    if (h.total < MAX_COUNT)
        h.total++;
    h.started = started < today ? started : today;
    h.has_started = true;
    bool written = write_history(&h);
    free(h.days);
    return written;
}

void mute_stats_summary_for(mute_day today, mute_stats_summary *summary)
{
    memset(summary, 0, sizeof(*summary));
    history h;
    read_history(&h);
    if (!h.present)
        return;
    summary->total = h.total;
    for (size_t index = 0; index < h.day_count; index++) {
        if (h.days[index].day == today)
            summary->today = h.days[index].count;
        if (h.days[index].day >= today - 6 && h.days[index].day <= today)
            summary->week += h.days[index].count;
    }
    bool has_reference = h.day_count || h.has_started;
    mute_day reference = h.day_count ? h.days[h.day_count - 1].day : h.started;
    if (has_reference && today > reference)
        summary->clean_days = today - reference;
    summary->best_clean_days = h.best_clean_days > summary->clean_days ? h.best_clean_days : summary->clean_days;
    if (h.day_count)
        mute_day_format(h.days[h.day_count - 1].day, summary->last_block);
    if (h.has_started)
        mute_day_format(h.started, summary->since);
    free(h.days);
}

bool mute_stats_start(mute_day today)
{
    history h;
    read_history(&h);
    free(h.days);
    if (h.present)
        return true;
    history fresh = {.present = true, .has_started = true, .started = today};
    return write_history(&fresh);
}

bool mute_stats_reset(bool restart, mute_day today)
{
    char *path = mute_stats_path();
    bool removed = mute_file_remove(path);
    free(path);
    return restart ? mute_stats_start(today) && removed : removed;
}
