#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include "files.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "unicode.h"

char *mute_path_join(const char *directory, const char *name)
{
    size_t left = strlen(directory), right = strlen(name);
    bool separator = left && directory[left - 1] != '/';
    char *path = mute_alloc(left + right + 2);
    memcpy(path, directory, left);
    if (separator)
        path[left++] = '/';
    memcpy(path + left, name, right + 1);
    return path;
}

static const char *home_directory(void)
{
    const char *home = getenv("HOME");
    if (home && home[0] == '/')
        return home;
    struct passwd *entry = getpwuid(getuid());
    return entry && entry->pw_dir ? entry->pw_dir : "/";
}

char *mute_config_dir(void)
{
    /* An empty or relative XDG_CONFIG_HOME is treated as unset, as the
       XDG Base Directory specification says. */
    const char *configured = getenv("XDG_CONFIG_HOME");
    char *base = configured && configured[0] == '/' ? mute_strdup(configured)
                                                    : mute_path_join(home_directory(), ".config");
    char *directory = mute_path_join(base, "mute-profanity");
    free(base);
    return directory;
}

static char *inside_config(const char *name)
{
    char *directory = mute_config_dir();
    char *path = mute_path_join(directory, name);
    free(directory);
    return path;
}

char *mute_config_path(void) { return inside_config("config.json"); }
char *mute_wordlist_dir(void) { return inside_config("wordlists"); }

mute_file_status mute_file_read(const char *path, size_t limit, bool follow, char **data, size_t *length)
{
    *data = NULL;
    *length = 0;
    /* O_NONBLOCK: a FIFO placed here must not hang the caller. O_NOFOLLOW
       also closes the check/open race for symbolic links. */
    int descriptor = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | (follow ? 0 : O_NOFOLLOW));
    if (descriptor < 0) {
        if (errno == ELOOP && !follow)
            return MUTE_FILE_SYMLINK;
        return errno == ENOENT || errno == ENOTDIR ? MUTE_FILE_MISSING : MUTE_FILE_ERROR;
    }
    struct stat info;
    mute_file_status status = MUTE_FILE_OK;
    if (fstat(descriptor, &info) != 0)
        status = MUTE_FILE_ERROR;
    else if (!S_ISREG(info.st_mode))
        status = MUTE_FILE_NOT_REGULAR;
    else if ((unsigned long long)info.st_size > limit)
        status = MUTE_FILE_TOO_LARGE;
    char *buffer = NULL;
    size_t used = 0;
    if (status == MUTE_FILE_OK) {
        buffer = mute_alloc(limit + 2);
        while (used <= limit) {
            ssize_t got = read(descriptor, buffer + used, limit + 1 - used);
            if (got < 0 && errno == EINTR)
                continue;
            if (got < 0)
                status = MUTE_FILE_ERROR;
            if (got <= 0)
                break;
            used += (size_t)got;
        }
        if (status == MUTE_FILE_OK && used > limit)
            status = MUTE_FILE_TOO_LARGE;
    }
    close(descriptor);
    if (status != MUTE_FILE_OK) {
        free(buffer);
        return status;
    }
    buffer[used] = '\0';
    *data = mute_realloc(buffer, used + 1);
    *length = used;
    return MUTE_FILE_OK;
}

bool mute_directory_create(const char *path)
{
    char *copy = mute_strdup(path);
    bool created = true;
    for (char *cursor = copy + 1;; cursor++) {
        if (*cursor != '/' && *cursor != '\0')
            continue;
        char saved = *cursor;
        *cursor = '\0';
        if (mkdir(copy, 0700) != 0 && errno != EEXIST) {
            created = false;
            break;
        }
        *cursor = saved;
        if (!saved)
            break;
    }
    free(copy);
    struct stat info;
    return created && stat(path, &info) == 0 && S_ISDIR(info.st_mode);
}

bool mute_file_write(const char *path, const char *prefix, const char *data, size_t length)
{
    const char *slash = strrchr(path, '/');
    if (!slash)
        return false;
    char *directory = mute_alloc((size_t)(slash - path) + 2);
    memcpy(directory, path, (size_t)(slash - path));
    directory[slash == path ? 1 : slash - path] = '\0';
    if (slash == path)
        directory[0] = '/';
    bool written = false;
    if (mute_directory_create(directory)) {
        size_t size = strlen(directory) + strlen(prefix) + 8;
        char *temporary = mute_alloc(size);
        snprintf(temporary, size, "%s/%sXXXXXX", directory, prefix);
        int descriptor = mkstemp(temporary);   /* created with mode 0600 */
        if (descriptor >= 0) {
            size_t done = 0;
            written = true;
            while (done < length) {
                ssize_t put = write(descriptor, data + done, length - done);
                if (put < 0 && errno == EINTR)
                    continue;
                if (put <= 0) {
                    written = false;
                    break;
                }
                done += (size_t)put;
            }
            if (close(descriptor) != 0)
                written = false;
            if (written && rename(temporary, path) != 0)
                written = false;
            if (!written)
                unlink(temporary);
        }
        free(temporary);
    }
    free(directory);
    return written;
}

bool mute_file_remove(const char *path) { return unlink(path) == 0 || errno == ENOENT; }

bool mute_file_exists(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0;
}

static int name_order(const void *left, const void *right)
{
    return strcmp(*(const char *const *)left, *(const char *const *)right);
}

bool mute_directory_list(const char *path, char ***names, size_t *count)
{
    *names = NULL;
    *count = 0;
    DIR *directory = opendir(path);
    if (!directory)
        return false;
    size_t capacity = 0;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        if (*count == capacity) {
            capacity = capacity ? capacity * 2 : 16;
            *names = mute_realloc(*names, capacity * sizeof(char *));
        }
        (*names)[(*count)++] = mute_strdup(entry->d_name);
    }
    closedir(directory);
    if (*count)
        qsort(*names, *count, sizeof(char *), name_order);
    return true;
}

void mute_names_free(char **names, size_t count)
{
    for (size_t index = 0; index < count; index++)
        free(names[index]);
    free(names);
}

#else
typedef int mute_files_posix_unused;
#endif
