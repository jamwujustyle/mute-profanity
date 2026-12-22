/* Local block counters: dates and counts, never typed text.

   One small file records how many times the filter reacted on each day. It
   exists to show progress (blocks today, days since the last one, the longest
   clean run). No word, application or time of day is stored. The track_stats
   setting turns it off; mute_stats_reset deletes what was collected. */
#ifndef MUTE_STATS_H
#define MUTE_STATS_H

#include <stdbool.h>

#define MUTE_STATS_FILE "stats.json"
#define MUTE_STATS_TEMPORARY ".stats-"

/* A calendar day as a count of days; only differences and order matter. */
typedef long mute_day;

typedef struct {
    long total, today, week, clean_days, best_clean_days;
    char last_block[11];   /* "YYYY-MM-DD", or empty */
    char since[11];
} mute_stats_summary;

mute_day mute_day_from(int year, int month, int day);
mute_day mute_day_today(void);
bool mute_day_parse(const char *text, mute_day *day);     /* strict YYYY-MM-DD */
void mute_day_format(mute_day day, char text[11]);

char *mute_stats_path(void);
/* Count one reaction for `today`. False when the file cannot be written:
   callers carry on, because counting is optional. */
bool mute_stats_record(mute_day today);
void mute_stats_summary_for(mute_day today, mute_stats_summary *summary);
/* Remember when counting began, so a clean run can be measured from it. */
bool mute_stats_start(mute_day today);
/* Delete the counters; with `restart`, begin counting again from today. */
bool mute_stats_reset(bool restart, mute_day today);

#endif
