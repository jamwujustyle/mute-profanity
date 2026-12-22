/* Reversible installation for the current user. No sudo, no system files. */
#ifndef MUTE_INSTALL_H
#define MUTE_INSTALL_H

#define MUTE_CLI_MARKER "# Managed by Mute: profanity command"
#define MUTE_ENGINE_PROGRAM "mute-engine"
#define MUTE_SETTINGS_PROGRAM "mute-settings"
#define MUTE_CLI_PROGRAM "profanity"

typedef struct {
    char *app;         /* the installed copy; wholly managed */
    char *component;   /* the IBus description of the two input methods */
    char *desktop;     /* the applications-menu entry */
    char *icon;
    char *dropin;      /* makes the session's IBus read the component folder */
    char *cli;         /* the profanity command in ~/.local/bin */
    char *extension;   /* the GNOME Shell cooldown extension */
} mute_install_paths;

void mute_install_paths_get(mute_install_paths *paths);
void mute_install_paths_clear(mute_install_paths *paths);

/* The folder this program runs from: the one that holds bin/ and assets/. Allocated; NULL if unknown. */
char *mute_install_root(void);
/* A program beside this one. Allocated. */
char *mute_install_sibling(const char *program);

/* The texts of the installed files. Allocated. */
char *mute_install_component_xml(const char *engine, const char *icon);
char *mute_install_dropin(const char *component_directory);
char *mute_install_desktop_entry(const char *settings_program);
char *mute_install_cli_wrapper(const char *program);

/* Each returns a process exit status and prints what it did, or why not. */
int mute_install(void);
int mute_uninstall(void);

#endif
