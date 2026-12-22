/* The few file operations the core needs, behind one interface per platform. */
#ifndef MUTE_FILES_H
#define MUTE_FILES_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    MUTE_FILE_OK,
    MUTE_FILE_MISSING,
    MUTE_FILE_TOO_LARGE,
    MUTE_FILE_SYMLINK,
    MUTE_FILE_NOT_REGULAR,
    MUTE_FILE_ERROR
} mute_file_status;

/* Read a whole file of at most `limit` bytes. `data` is allocated and
   terminated. With `follow` false, a symbolic link is refused. */
mute_file_status mute_file_read(const char *path, size_t limit, bool follow, char **data, size_t *length);

/* Replace `path` with `data` in one step, so readers and file watchers only
   ever see a complete file. The temporary file is named `prefix` plus random
   characters and lives in the same directory, which is created if missing
   and is private to the user. */
bool mute_file_write(const char *path, const char *prefix, const char *data, size_t length);

/* True when the file is gone afterwards. */
bool mute_file_remove(const char *path);
bool mute_file_exists(const char *path);
bool mute_directory_create(const char *path);

/* The names in a directory, sorted by bytes; false when it cannot be read. */
bool mute_directory_list(const char *path, char ***names, size_t *count);
void mute_names_free(char **names, size_t count);

char *mute_path_join(const char *directory, const char *name);

/* The folder for settings, counters and word lists, and paths inside it. */
char *mute_config_dir(void);
char *mute_config_path(void);
char *mute_wordlist_dir(void);

#ifdef _WIN32
#include <wchar.h>
/* Text between UTF-8, used everywhere in the app, and the UTF-16 of the
   Windows interfaces. Both results are allocated. */
wchar_t *mute_wide(const char *text);
char *mute_narrow(const wchar_t *text);
#endif

#endif
