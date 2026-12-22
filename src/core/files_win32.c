/* The file operations of files.h on Windows. Paths are UTF-8 here and
   UTF-16 at every call into the system, so names in any script work. */
#ifdef _WIN32

#include "files.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "unicode.h"

wchar_t *mute_wide(const char *text)
{
    int needed = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    wchar_t *wide = mute_alloc((size_t)(needed > 0 ? needed : 1) * sizeof(wchar_t));
    if (needed <= 0 || !MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, needed))
        wide[0] = L'\0';
    return wide;
}

char *mute_narrow(const wchar_t *text)
{
    int needed = WideCharToMultiByte(CP_UTF8, 0, text, -1, NULL, 0, NULL, NULL);
    char *narrow = mute_alloc((size_t)(needed > 0 ? needed : 1));
    if (needed <= 0 || !WideCharToMultiByte(CP_UTF8, 0, text, -1, narrow, needed, NULL, NULL))
        narrow[0] = '\0';
    return narrow;
}

static bool is_separator(char c) { return c == '\\' || c == '/'; }

char *mute_path_join(const char *directory, const char *name)
{
    size_t left = strlen(directory), right = strlen(name);
    bool separator = left && !is_separator(directory[left - 1]);
    char *path = mute_alloc(left + right + 2);
    memcpy(path, directory, left);
    if (separator)
        path[left++] = '\\';
    memcpy(path + left, name, right + 1);
    return path;
}

/* An environment variable as UTF-8, or NULL when it is unset or empty. Allocated. */
static char *environment(const wchar_t *name)
{
    DWORD size = GetEnvironmentVariableW(name, NULL, 0);
    if (size <= 1)
        return NULL;
    wchar_t *wide = mute_alloc(size * sizeof(wchar_t));
    DWORD written = GetEnvironmentVariableW(name, wide, size);
    char *value = written && written < size ? mute_narrow(wide) : NULL;
    free(wide);
    return value;
}

char *mute_config_dir(void)
{
    /* XDG_CONFIG_HOME is honoured here as well: the checks use it to keep
       every file inside a temporary folder. */
    char *configured = environment(L"XDG_CONFIG_HOME");
    if (configured) {
        char *directory = mute_path_join(configured, "mute-profanity");
        free(configured);
        return directory;
    }
    char *base = environment(L"LOCALAPPDATA");
    if (!base) {
        char *profile = environment(L"USERPROFILE");
        base = mute_path_join(profile ? profile : "C:\\", "AppData\\Local");
        free(profile);
    }
    char *directory = mute_path_join(base, "Mute");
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
    wchar_t *wide = mute_wide(path);
    /* Backup semantics let a folder be opened, so that it can be told from a
       file that cannot be read. Sharing everything: a reader never blocks the
       writer that replaces the file. */
    HANDLE file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                              OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | (follow ? 0 : FILE_FLAG_OPEN_REPARSE_POINT),
                              NULL);
    DWORD failure = GetLastError();
    free(wide);
    if (file == INVALID_HANDLE_VALUE)
        return failure == ERROR_FILE_NOT_FOUND || failure == ERROR_PATH_NOT_FOUND || failure == ERROR_INVALID_NAME
                   ? MUTE_FILE_MISSING : MUTE_FILE_ERROR;
    mute_file_status status = MUTE_FILE_OK;
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(file, &info))
        status = MUTE_FILE_ERROR;
    else if (!follow && (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        status = MUTE_FILE_SYMLINK;
    else if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || GetFileType(file) != FILE_TYPE_DISK)
        status = MUTE_FILE_NOT_REGULAR;
    else if ((((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow) > limit)
        status = MUTE_FILE_TOO_LARGE;
    char *buffer = NULL;
    size_t used = 0;
    if (status == MUTE_FILE_OK) {
        buffer = mute_alloc(limit + 2);
        while (used <= limit) {
            DWORD got = 0;
            size_t wanted = limit + 1 - used;
            if (!ReadFile(file, buffer + used, wanted > 0x40000000 ? 0x40000000 : (DWORD)wanted, &got, NULL)) {
                status = MUTE_FILE_ERROR;
                break;
            }
            if (!got)
                break;
            used += got;
        }
        if (status == MUTE_FILE_OK && used > limit)
            status = MUTE_FILE_TOO_LARGE;
    }
    CloseHandle(file);
    if (status != MUTE_FILE_OK) {
        free(buffer);
        return status;
    }
    buffer[used] = '\0';
    *data = mute_realloc(buffer, used + 1);
    *length = used;
    return MUTE_FILE_OK;
}

static bool is_directory(const wchar_t *path)
{
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool mute_directory_create(const char *path)
{
    wchar_t *wide = mute_wide(path);
    size_t length = wcslen(wide);
    /* Create each missing part in turn; the drive or share at the front exists already. */
    for (size_t index = 1; index <= length; index++) {
        if (index < length && wide[index] != L'\\' && wide[index] != L'/')
            continue;
        wchar_t saved = wide[index];
        wide[index] = L'\0';
        if (wide[index - 1] != L':' && wide[index - 1] != L'\\' && wide[index - 1] != L'/' && !is_directory(wide))
            CreateDirectoryW(wide, NULL);
        wide[index] = saved;
    }
    bool created = is_directory(wide);
    free(wide);
    return created;
}

bool mute_file_write(const char *path, const char *prefix, const char *data, size_t length)
{
    size_t cut = strlen(path);
    while (cut && !is_separator(path[cut - 1]))
        cut--;
    if (cut < 2)
        return false;
    char *directory = mute_alloc(cut);
    memcpy(directory, path, cut - 1);
    directory[cut - 1] = '\0';
    bool written = false;
    if (mute_directory_create(directory)) {
        static LONG counter;
        HANDLE file = INVALID_HANDLE_VALUE;
        wchar_t *temporary = NULL;
        /* The temporary name only has to be free; CREATE_NEW refuses one that is taken. */
        for (int attempt = 0; attempt < 16 && file == INVALID_HANDLE_VALUE; attempt++) {
            char name[96];
            unsigned long long unique = ((unsigned long long)GetCurrentProcessId() << 32) ^ GetTickCount64()
                                        ^ ((unsigned long long)InterlockedIncrement(&counter) << 20);
            wsprintfA(name, "%.60s%08lx%04lx", prefix, (unsigned long)(unique & 0xFFFFFFFFul),
                      (unsigned long)((unique >> 32) & 0xFFFFul));
            char *candidate = mute_path_join(directory, name);
            free(temporary);
            temporary = mute_wide(candidate);
            free(candidate);
            file = CreateFileW(temporary, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            if (file == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS)
                break;
        }
        if (file != INVALID_HANDLE_VALUE) {
            size_t done = 0;
            written = true;
            while (written && done < length) {
                DWORD put = 0;
                size_t left = length - done;
                written = WriteFile(file, data + done, left > 0x40000000 ? 0x40000000 : (DWORD)left, &put, NULL) && put;
                done += put;
            }
            if (!CloseHandle(file))
                written = false;
            if (written) {
                wchar_t *target = mute_wide(path);
                /* A reader that holds the old file open for a moment (an
                   antivirus, another copy of the app) can refuse the swap:
                   try again briefly before giving up. */
                written = false;
                for (int attempt = 0; attempt < 20 && !written; attempt++) {
                    written = MoveFileExW(temporary, target, MOVEFILE_REPLACE_EXISTING) != 0;
                    if (!written)
                        Sleep(10);
                }
                free(target);
            }
            if (!written)
                DeleteFileW(temporary);
        }
        free(temporary);
    }
    free(directory);
    return written;
}

bool mute_file_remove(const char *path)
{
    wchar_t *wide = mute_wide(path);
    bool removed = DeleteFileW(wide) != 0;
    DWORD failure = GetLastError();
    free(wide);
    return removed || failure == ERROR_FILE_NOT_FOUND || failure == ERROR_PATH_NOT_FOUND;
}

bool mute_file_exists(const char *path)
{
    wchar_t *wide = mute_wide(path);
    bool exists = GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES;
    free(wide);
    return exists;
}

static int name_order(const void *left, const void *right)
{
    return strcmp(*(const char *const *)left, *(const char *const *)right);
}

bool mute_directory_list(const char *path, char ***names, size_t *count)
{
    *names = NULL;
    *count = 0;
    char *pattern = mute_path_join(path, "*");
    wchar_t *wide = mute_wide(pattern);
    free(pattern);
    WIN32_FIND_DATAW entry;
    HANDLE search = FindFirstFileW(wide, &entry);
    DWORD failure = GetLastError();
    free(wide);
    if (search == INVALID_HANDLE_VALUE) {
        /* An empty drive root has no entries at all; a folder always has "." */
        wchar_t *directory = mute_wide(path);
        bool exists = failure == ERROR_FILE_NOT_FOUND && is_directory(directory);
        free(directory);
        return exists;
    }
    size_t capacity = 0;
    do {
        if (!wcscmp(entry.cFileName, L".") || !wcscmp(entry.cFileName, L".."))
            continue;
        if (*count == capacity) {
            capacity = capacity ? capacity * 2 : 16;
            *names = mute_realloc(*names, capacity * sizeof(char *));
        }
        (*names)[(*count)++] = mute_narrow(entry.cFileName);
    } while (FindNextFileW(search, &entry));
    FindClose(search);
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
typedef int mute_files_win32_unused;
#endif
