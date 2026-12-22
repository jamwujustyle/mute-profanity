/* The terminal commands that only read and write the app's own files:
   pause, resume, check, allow, block, forget, words and stats. They behave
   and read the same on every system; switching the filter on and off, the
   installation and the diagnostics belong to each platform. */
#ifndef MUTE_COMMANDS_H
#define MUTE_COMMANDS_H

#include <stdbool.h>

#include "json.h"

typedef struct {
    const char *program;    /* the name used in usage lines: "profanity" or "Mute.exe" */
    mute_buffer out, err;   /* UTF-8 text for standard output and standard error */
    bool changed;           /* settings were saved: a running guard should read them again */
} mute_command_io;

void mute_command_io_free(mute_command_io *io);

/* True for the commands handled here. */
bool mute_command_shared(const char *command);
/* Whether a command takes words after its name. */
bool mute_command_takes_words(const char *command);
/* Run one of them; the result is the exit status. `reset` is the --reset
   option of stats. */
int mute_command_run(mute_command_io *io, const char *command, int count, char **arguments, bool reset);

/* The local time of day of a moment, as "HH:MM"; empty when it cannot be told. */
void mute_clock_text(double moment, char text[6]);

#endif
