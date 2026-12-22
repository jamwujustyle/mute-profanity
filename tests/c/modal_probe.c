/* The C client of the GNOME cooldown, one call per run.

   tools/test-gnome.sh uses it to show and hide the cooldown in a private
   GNOME Shell, so that the client the engine is built with is checked
   against the real extension. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/linux/modal.h"

int main(int argc, char **argv)
{
    bool result = true;
    if (argc == 3 && !strcmp(argv[1], "show")) {
        result = mute_modal_show(strtod(argv[2], NULL), NULL);
    } else if (argc == 8 && !strcmp(argv[1], "present")) {
        mute_modal_details details = {.strikes = (unsigned)strtoul(argv[3], NULL, 10),
                                      .base_seconds = (unsigned)strtoul(argv[4], NULL, 10),
                                      .counted = true,
                                      .today = strtoul(argv[5], NULL, 10),
                                      .week = strtoul(argv[6], NULL, 10),
                                      .best_clean_days = strtoul(argv[7], NULL, 10),
                                      .total = strtoul(argv[5], NULL, 10)};
        result = mute_modal_show(strtod(argv[2], NULL), &details);
    } else if (argc == 2 && !strcmp(argv[1], "hide")) {
        result = mute_modal_hide();
    } else if (argc == 2 && !strcmp(argv[1], "available")) {
        result = mute_modal_available();
    } else if (argc == 2 && !strcmp(argv[1], "enable")) {
        result = mute_modal_request_enable();
    } else if (argc == 2 && !strcmp(argv[1], "disable")) {
        mute_modal_disable();
    } else {
        fputs("usage: modal-probe show SECONDS | present SECONDS STRIKES BASE TODAY WEEK BEST | hide | available | "
              "enable | disable\n",
              stderr);
        return 2;
    }
    puts(result ? "true" : "false");
    return 0;
}
