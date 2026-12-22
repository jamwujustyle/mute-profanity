/* Prints the IBus component description the installer writes, for the
   private session of tools/test-ibus.sh:  component-probe ENGINE ICON  */
#include <glib.h>
#include <stdio.h>

#include "../../src/linux/install.h"

int main(int argc, char **argv) {
    if (argc != 3) {
        fputs("usage: component-probe ENGINE ICON\n", stderr);
        return 2;
    }
    char *text = mute_install_component_xml(argv[1], argv[2]);
    fputs(text, stdout);
    g_free(text);
    return 0;
}
