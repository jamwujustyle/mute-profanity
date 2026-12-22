#define _XOPEN_SOURCE 700

#include "install.h"

#include <errno.h>
#include <ftw.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../core/files.h"
#include "../core/json.h"
#include "../core/version.h"
#include "desktop.h"
#include "modal.h"

/* An absolute folder from the environment, or the default below the home folder. */
static char *base_directory(const char *variable, const char *fallback)
{
    const char *value = g_getenv(variable);
    if (value && g_path_is_absolute(value))
        return g_strdup(value);
    return g_build_filename(g_get_home_dir(), fallback, NULL);
}

void mute_install_paths_get(mute_install_paths *paths)
{
    char *data = base_directory("XDG_DATA_HOME", ".local/share");
    char *config = base_directory("XDG_CONFIG_HOME", ".config");
    paths->app = g_build_filename(data, "mute-profanity", NULL);
    paths->component = g_build_filename(paths->app, "ibus", "mute-profanity.xml", NULL);
    paths->desktop = g_build_filename(data, "applications", "mute-profanity.desktop", NULL);
    paths->icon = g_build_filename(data, "icons", "hicolor", "scalable", "apps", "mute-profanity.svg", NULL);
    paths->dropin = g_build_filename(config, "systemd", "user", MUTE_IBUS_SERVICE ".d", "60-mute-profanity.conf", NULL);
    paths->cli = g_build_filename(g_get_home_dir(), ".local", "bin", MUTE_CLI_PROGRAM, NULL);
    paths->extension = g_build_filename(data, "gnome-shell", "extensions", MUTE_MODAL_UUID, NULL);
    g_free(data);
    g_free(config);
}

void mute_install_paths_clear(mute_install_paths *paths)
{
    g_free(paths->app);
    g_free(paths->component);
    g_free(paths->desktop);
    g_free(paths->icon);
    g_free(paths->dropin);
    g_free(paths->cli);
    g_free(paths->extension);
    memset(paths, 0, sizeof(*paths));
}

char *mute_install_sibling(const char *program)
{
    gchar *self = g_file_read_link("/proc/self/exe", NULL);
    if (!self)
        return NULL;
    gchar *directory = g_path_get_dirname(self);
    gchar *path = g_build_filename(directory, program, NULL);
    g_free(directory);
    g_free(self);
    return path;
}

char *mute_install_root(void)
{
    gchar *self = g_file_read_link("/proc/self/exe", NULL);
    if (!self)
        return NULL;
    gchar *directory = g_path_get_dirname(self);
    gchar *root = g_path_get_dirname(directory);
    g_free(directory);
    g_free(self);
    return root;
}

/* ---- the texts of the installed files ---- */

static void append_element(GString *out, const char *indent, const char *name, const char *value)
{
    if (!*value) {
        g_string_append_printf(out, "%s<%s />\n", indent, name);
        return;
    }
    gchar *escaped = g_markup_escape_text(value, -1);
    g_string_append_printf(out, "%s<%s>%s</%s>\n", indent, name, escaped, name);
    g_free(escaped);
}

char *mute_install_component_xml(const char *engine, const char *icon)
{
    /* IBus splits the command like a shell does. */
    gchar *command = g_shell_quote(engine);
    GString *out = g_string_new("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<component>\n");
    append_element(out, "  ", "name", "org.freedesktop.IBus.MuteProfanity");
    append_element(out, "  ", "description", "Тише — offline profanity input filter");
    append_element(out, "  ", "exec", command);
    append_element(out, "  ", "version", MUTE_VERSION);
    append_element(out, "  ", "author", "Mute contributors");
    append_element(out, "  ", "license", "MIT");
    append_element(out, "  ", "homepage", "");
    append_element(out, "  ", "textdomain", "mute-profanity");
    g_string_append(out, "  <engines>\n");
    static const char *const engines[2][4] = {{"en", "us", "Тише EN — English", "M·en"},
                                              {"ru", "ru", "Тише RU — Русский", "M·ру"}};
    for (int index = 0; index < 2; index++) {
        gchar *name = g_strconcat("mute-", engines[index][0], NULL);
        g_string_append(out, "    <engine>\n");
        append_element(out, "      ", "name", name);
        append_element(out, "      ", "longname", engines[index][2]);
        append_element(out, "      ", "description", "Локальная проверка слов; Ctrl+Shift+F12 — пауза");
        append_element(out, "      ", "language", engines[index][0]);
        append_element(out, "      ", "license", "MIT");
        append_element(out, "      ", "author", "Mute contributors");
        append_element(out, "      ", "icon", icon);
        append_element(out, "      ", "layout", engines[index][1]);
        append_element(out, "      ", "symbol", engines[index][3]);
        g_string_append(out, "    </engine>\n");
        g_free(name);
    }
    g_string_append(out, "  </engines>\n</component>\n");
    g_free(command);
    return g_string_free(out, FALSE);
}

/* `text` with a backslash before each of `special`; `doubled` is written twice. */
static void append_escaped(GString *out, const char *text, const char *special, char doubled)
{
    for (; *text; text++) {
        if (*text == doubled)
            g_string_append_c(out, doubled);
        else if (strchr(special, *text))
            g_string_append_c(out, '\\');
        g_string_append_c(out, *text);
    }
}

char *mute_install_dropin(const char *component_directory)
{
    /* A component path replaces IBus defaults: retain the system engines. */
    gchar *value = g_strconcat("IBUS_COMPONENT_PATH=", component_directory, ":/usr/share/ibus/component", NULL);
    GString *out = g_string_new("[Service]\nEnvironment=\"");
    append_escaped(out, value, "\\\"", '%');
    /* IBus's cache can otherwise reuse the registry from before this path
       existed. Scan once at session startup; this introduces no polling. */
    g_string_append(out, "\"\nExecStart=\n"
                         "ExecStart=/bin/sh -c 'exec /usr/bin/ibus-daemon --cache none --panel disable "
                         "$([ \"$XDG_SESSION_TYPE\" = \"x11\" ] && echo \"--xim\")'\n");
    g_free(value);
    return g_string_free(out, FALSE);
}

char *mute_install_desktop_entry(const char *settings_program)
{
    GString *out = g_string_new("[Desktop Entry]\nType=Application\nName=Тише / Mute\n"
                                "Comment=Локальный фильтр мата: русский и английский\nExec=\"");
    append_escaped(out, settings_program, "\\\"`$", '%');
    g_string_append(out, "\"\nIcon=mute-profanity\nTerminal=false\nCategories=Utility;Accessibility;\n"
                         "StartupNotify=true\n");
    return g_string_free(out, FALSE);
}

char *mute_install_cli_wrapper(const char *program)
{
    gchar *quoted = g_shell_quote(program);
    gchar *text = g_strdup_printf("#!/bin/sh\n%s\nexec %s \"$@\"\n", MUTE_CLI_MARKER, quoted);
    g_free(quoted);
    return text;
}

/* ---- files ---- */

static gboolean write_file(const char *path, const char *text, gssize length, int mode, GError **error)
{
    gchar *directory = g_path_get_dirname(path);
    gboolean made = g_mkdir_with_parents(directory, 0755) == 0;
    if (!made)
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno), "Cannot create %s: %s", directory, g_strerror(errno));
    g_free(directory);
    /* Written beside the target and renamed over it, so a program that is
       running from the old file keeps working. */
    if (!made || !g_file_set_contents(path, text, length, error))
        return FALSE;
    if (g_chmod(path, mode) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno), "Cannot set permissions of %s: %s", path, g_strerror(errno));
        return FALSE;
    }
    return TRUE;
}

static gboolean copy_file(const char *source, const char *target, int mode, GError **error)
{
    gchar *contents = NULL;
    gsize length = 0;
    if (!g_file_get_contents(source, &contents, &length, error))
        return FALSE;
    gboolean written = write_file(target, contents, (gssize)length, mode, error);
    g_free(contents);
    return written;
}

static int remove_entry(const char *path, const struct stat *info, int type, struct FTW *walk)
{
    (void)info;
    (void)type;
    (void)walk;
    return remove(path);
}

/* Delete a folder that this program owns, without following links out of it. */
static void remove_tree(const char *path)
{
    struct stat info;
    if (lstat(path, &info) != 0)
        return;
    if (S_ISDIR(info.st_mode))
        nftw(path, remove_entry, 16, FTW_DEPTH | FTW_PHYS);
    else
        unlink(path);
}

static gboolean same_folder(const char *a, const char *b)
{
    char *first = realpath(a, NULL), *second = realpath(b, NULL);
    gboolean same = first && second && !strcmp(first, second);
    free(first);
    free(second);
    return same;
}

/* The profanity command is ours to write when nothing is there, or when what
   is there is the wrapper this program wrote earlier. */
static gboolean cli_is_ours(const char *path, gboolean *exists)
{
    struct stat info;
    *exists = lstat(path, &info) == 0;
    if (!*exists)
        return TRUE;
    gchar *contents = NULL;
    gboolean ours = S_ISREG(info.st_mode) && g_file_get_contents(path, &contents, NULL, NULL)
                    && strstr(contents, MUTE_CLI_MARKER) != NULL;
    g_free(contents);
    return ours;
}

static gboolean run_quietly(const char *const *arguments)
{
    GSubprocess *process = g_subprocess_newv(arguments, G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
    if (!process)
        return FALSE;
    gboolean finished = g_subprocess_wait(process, NULL, NULL) && g_subprocess_get_successful(process);
    g_object_unref(process);
    return finished;
}

/* ---- install and uninstall ---- */

static gboolean install_files(const mute_install_paths *paths, const char *source, GError **error)
{
    static const char *const programs[] = {MUTE_CLI_PROGRAM, MUTE_ENGINE_PROGRAM, MUTE_SETTINGS_PROGRAM};
    static const char *const extension_files[] = {"metadata.json", "extension.js"};
    gboolean ok = TRUE;

    gchar *icon_source = g_build_filename(source, "assets", "mute-profanity.svg", NULL);
    gchar *extension_source = g_build_filename(source, "assets", "gnome-extension", NULL);
    for (gsize index = 0; ok && index < G_N_ELEMENTS(programs); index++) {
        gchar *program = g_build_filename(source, "bin", programs[index], NULL);
        if (!g_file_test(program, G_FILE_TEST_IS_EXECUTABLE)) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "this copy of Mute is incomplete: bin/%s is missing", programs[index]);
            ok = FALSE;
        }
        g_free(program);
    }
    for (gsize index = 0; ok && index < G_N_ELEMENTS(extension_files); index++) {
        gchar *file = g_build_filename(extension_source, extension_files[index], NULL);
        if (!g_file_test(file, G_FILE_TEST_IS_REGULAR)) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "this copy of Mute is incomplete: assets/gnome-extension/%s is missing", extension_files[index]);
            ok = FALSE;
        }
        g_free(file);
    }
    if (ok && !g_file_test(icon_source, G_FILE_TEST_IS_REGULAR)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "this copy of Mute is incomplete: assets/mute-profanity.svg is missing");
        ok = FALSE;
    }
    /* The settings window needs GTK. Find out before anything is written. */
    gchar *settings_source = g_build_filename(source, "bin", MUTE_SETTINGS_PROGRAM, NULL);
    const char *const probe[] = {settings_source, "--version", NULL};
    if (ok && !run_quietly(probe)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "the settings window cannot start; GTK 3 seems to be missing. Install it with:\n"
                            "  sudo apt install libgtk-3-0 libibus-1.0-5");
        ok = FALSE;
    }
    g_free(settings_source);

    if (ok && g_mkdir_with_parents(paths->app, 0755) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno), "Cannot create %s: %s", paths->app, g_strerror(errno));
        ok = FALSE;
    }
    if (ok && !same_folder(source, paths->app)) {
        for (gsize index = 0; ok && index < G_N_ELEMENTS(programs); index++) {
            gchar *from = g_build_filename(source, "bin", programs[index], NULL);
            gchar *to = g_build_filename(paths->app, "bin", programs[index], NULL);
            ok = copy_file(from, to, 0755, error);
            g_free(from);
            g_free(to);
        }
        for (gsize index = 0; ok && index < G_N_ELEMENTS(extension_files); index++) {
            gchar *from = g_build_filename(extension_source, extension_files[index], NULL);
            gchar *to = g_build_filename(paths->app, "assets", "gnome-extension", extension_files[index], NULL);
            ok = copy_file(from, to, 0644, error);
            g_free(from);
            g_free(to);
        }
        if (ok) {
            gchar *to = g_build_filename(paths->app, "assets", "mute-profanity.svg", NULL);
            ok = copy_file(icon_source, to, 0644, error);
            g_free(to);
        }
        static const char *const documents[] = {"README.md", "LICENSE"};
        for (gsize index = 0; ok && index < G_N_ELEMENTS(documents); index++) {
            gchar *from = g_build_filename(source, documents[index], NULL);
            gchar *to = g_build_filename(paths->app, documents[index], NULL);
            if (g_file_test(from, G_FILE_TEST_IS_REGULAR))
                ok = copy_file(from, to, 0644, error);
            g_free(from);
            g_free(to);
        }
        /* What the Python versions up to 0.3 kept in this folder. */
        static const char *const former[] = {"run.py", "mute_profanity", "install-linux.sh", "BUILDING.md", "VERIFICATION.md"};
        for (gsize index = 0; ok && index < G_N_ELEMENTS(former); index++) {
            gchar *old = g_build_filename(paths->app, former[index], NULL);
            remove_tree(old);
            g_free(old);
        }
    }

    gchar *engine = g_build_filename(paths->app, "bin", MUTE_ENGINE_PROGRAM, NULL);
    gchar *settings = g_build_filename(paths->app, "bin", MUTE_SETTINGS_PROGRAM, NULL);
    gchar *command = g_build_filename(paths->app, "bin", MUTE_CLI_PROGRAM, NULL);
    if (ok)
        ok = copy_file(icon_source, paths->icon, 0644, error);
    if (ok) {
        gchar *text = mute_install_component_xml(engine, paths->icon);
        ok = write_file(paths->component, text, -1, 0644, error);
        g_free(text);
    }
    /* The Shell extension and the command it runs for the emergency pause. */
    if (ok && g_mkdir_with_parents(paths->extension, 0700) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno), "Cannot create %s: %s", paths->extension, g_strerror(errno));
        ok = FALSE;
    }
    for (gsize index = 0; ok && index < G_N_ELEMENTS(extension_files); index++) {
        gchar *from = g_build_filename(extension_source, extension_files[index], NULL);
        gchar *to = g_build_filename(paths->extension, extension_files[index], NULL);
        ok = copy_file(from, to, 0644, error);
        g_free(from);
        g_free(to);
    }
    if (ok) {
        mute_buffer bridge = {0};
        mute_buffer_text(&bridge, "{\"entry_path\": ");
        mute_buffer_json_string(&bridge, command);
        mute_buffer_text(&bridge, "}\n");
        gchar *to = g_build_filename(paths->extension, "bridge.json", NULL);
        ok = write_file(to, bridge.data, (gssize)bridge.length, 0600, error);
        g_free(to);
        mute_buffer_free(&bridge);
    }
    if (ok) {
        gchar *directory = g_path_get_dirname(paths->component);
        gchar *text = mute_install_dropin(directory);
        ok = write_file(paths->dropin, text, -1, 0644, error);
        g_free(text);
        g_free(directory);
    }
    if (ok) {
        gchar *text = mute_install_desktop_entry(settings);
        ok = write_file(paths->desktop, text, -1, 0644, error);
        g_free(text);
    }
    if (ok) {
        char *lists = mute_wordlist_dir();
        mute_directory_create(lists);
        free(lists);
        gchar *text = mute_install_cli_wrapper(command);
        ok = write_file(paths->cli, text, -1, 0755, error);
        g_free(text);
    }
    g_free(engine);
    g_free(settings);
    g_free(command);
    g_free(icon_source);
    g_free(extension_source);
    return ok;
}

int mute_install(void)
{
    GError *error = NULL;
    mute_install_paths paths;
    mute_install_paths_get(&paths);
    gchar *source = mute_install_root();
    const char *const all[] = {paths.app, paths.component, paths.desktop, paths.icon, paths.dropin, paths.cli, paths.extension};
    gboolean exists = FALSE;
    if (!source) {
        g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_FAILED, "cannot find the folder this program runs from");
    } else {
        /* A colon would split the component path; a line break would split a file. */
        for (gsize index = 0; !error && index < G_N_ELEMENTS(all); index++)
            if (strpbrk(all[index], "\n\r:"))
                g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME, "the installation path contains unsupported characters");
    }
    if (!error && !cli_is_ours(paths.cli, &exists))
        g_set_error(&error, G_IO_ERROR, G_IO_ERROR_EXISTS, "another command already exists at %s; it has not been replaced", paths.cli);
    if (!error)
        install_files(&paths, source, &error);
    g_free(source);
    if (error) {
        fprintf(stderr, "Installation could not be completed: %s\n", error->message);
        g_error_free(error);
        mute_install_paths_clear(&paths);
        return 1;
    }
    const char *const reload[] = {"systemctl", "--user", "daemon-reload", NULL};
    gboolean reloaded = run_quietly(reload);
    puts("Mute is installed for the current user. Open Mute from the applications menu for settings.");
    puts("Start the background filter in Settings, or run:");
    puts("  profanity on");
    puts("Activation loads Mute and replaces ordinary US/RU sources; other layouts are preserved.");
    puts("For full desktop cooldown in GNOME, sign out and back in once after activation.");
    if (!reloaded)
        puts("The session bus is unavailable. Enable the filter from your GNOME session.");
    mute_install_paths_clear(&paths);
    return 0;
}

int mute_uninstall(void)
{
    /* Remove input-source references first. On failure leave launchable
       engines installed, so the selected keyboard cannot point at missing code. */
    GError *error = NULL;
    if (!mute_desktop_restore_sources(&error)) {
        fprintf(stderr, "Mute was not removed: %s\n", error->message);
        g_error_free(error);
        return 1;
    }
    mute_modal_disable();
    mute_install_paths paths;
    mute_install_paths_get(&paths);
    const char *const files[] = {paths.component, paths.desktop, paths.icon, paths.dropin};
    for (gsize index = 0; index < G_N_ELEMENTS(files); index++)
        unlink(files[index]);
    gboolean exists = FALSE;
    if (cli_is_ours(paths.cli, &exists) && exists)
        unlink(paths.cli);
    /* Both folders are wholly managed; dictionaries and settings live elsewhere. */
    gchar *name = g_path_get_basename(paths.extension);
    if (!strcmp(name, MUTE_MODAL_UUID))
        remove_tree(paths.extension);
    g_free(name);
    name = g_path_get_basename(paths.app);
    if (!strcmp(name, "mute-profanity"))
        remove_tree(paths.app);
    g_free(name);
    const char *const reload[] = {"systemctl", "--user", "daemon-reload", NULL};
    run_quietly(reload);
    puts("Mute was removed. Dictionaries and settings were preserved. Sign out and back in to finish.");
    mute_install_paths_clear(&paths);
    return 0;
}
