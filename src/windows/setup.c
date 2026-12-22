/* The app for one Windows user: a copy of the program in the settings folder,
   a start at sign-in and a Start Menu entry. No administrator access is used. */
#define COBJMACROS
#include <stdlib.h>
#include <string.h>

#include "app.h"

#include <objbase.h>
#include <shlobj.h>

#include "../core/config.h"
#include "../core/files.h"
#include "../core/matcher.h"
#include "../core/version.h"
#include "../core/wordlists.h"

static const wchar_t RUN_KEY[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t RUN_NAME[] = L"MuteProfanity";

wchar_t *mute_self_path(void)
{
    DWORD size = MAX_PATH;
    for (;;) {
        wchar_t *path = mute_alloc(size * sizeof(wchar_t));
        DWORD length = GetModuleFileNameW(NULL, path, size);
        if (length && length < size)
            return path;
        free(path);
        if (!length || size > 32768)
            return mute_wide("");
        size *= 2;
    }
}

char *mute_setup_application_dir(void)
{
    char *directory = mute_config_dir(), *application = mute_path_join(directory, "application");
    free(directory);
    return application;
}

static wchar_t *installed_program(void)
{
    char *directory = mute_setup_application_dir(), *program = mute_path_join(directory, MUTE_PROGRAM);
    wchar_t *wide = mute_wide(program);
    free(program);
    free(directory);
    return wide;
}

static bool same_file(const wchar_t *left, const wchar_t *right)
{
    wchar_t full_left[MAX_PATH], full_right[MAX_PATH];
    if (!GetFullPathNameW(left, MAX_PATH, full_left, NULL) || !GetFullPathNameW(right, MAX_PATH, full_right, NULL))
        return false;
    return CompareStringOrdinal(full_left, -1, full_right, -1, TRUE) == CSTR_EQUAL;
}

static bool same_contents(const wchar_t *left, const wchar_t *right)
{
    HANDLE files[2] = {CreateFileW(left, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL),
                       CreateFileW(right, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL)};
    bool same = files[0] != INVALID_HANDLE_VALUE && files[1] != INVALID_HANDLE_VALUE;
    static char blocks[2][65536];
    while (same) {
        DWORD got[2] = {0, 0};
        if (!ReadFile(files[0], blocks[0], sizeof(blocks[0]), &got[0], NULL)
            || !ReadFile(files[1], blocks[1], sizeof(blocks[1]), &got[1], NULL))
            same = false;
        else if (got[0] != got[1] || memcmp(blocks[0], blocks[1], got[0]))
            same = false;
        else if (!got[0])
            break;
    }
    for (int index = 0; index < 2; index++)
        if (files[index] != INVALID_HANDLE_VALUE)
            CloseHandle(files[index]);
    return same;
}

/* True when the installed copy is missing or is not this program. */
static bool needs_update(void)
{
    wchar_t *self = mute_self_path(), *installed = installed_program();
    bool needed = !same_file(self, installed) && !same_contents(self, installed);
    free(self);
    free(installed);
    return needed;
}

/* Start the guard at sign-in, or stop doing so. */
static bool startup(bool enable)
{
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL) != ERROR_SUCCESS)
        return false;
    LSTATUS result;
    if (enable) {
        wchar_t *program = installed_program(), command[MAX_PATH + 32];
        int length = wsprintfW(command, L"\"%s\" engine", program);
        result = RegSetValueExW(key, RUN_NAME, 0, REG_SZ, (const BYTE *)command, (DWORD)(length + 1) * sizeof(wchar_t));
        free(program);
    } else {
        result = RegDeleteValueW(key, RUN_NAME);
        if (result == ERROR_FILE_NOT_FOUND)
            result = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

/* %APPDATA%\Microsoft\Windows\Start Menu\Programs\Mute.lnk; allocated. */
static wchar_t *shortcut_path(bool create_folder)
{
    wchar_t base[MAX_PATH];
    DWORD length = GetEnvironmentVariableW(L"APPDATA", base, MAX_PATH);
    if (!length || length >= MAX_PATH)
        return NULL;
    char *appdata = mute_narrow(base), *folder = mute_path_join(appdata, "Microsoft\\Windows\\Start Menu\\Programs");
    if (create_folder)
        mute_directory_create(folder);
    char *path = mute_path_join(folder, "Mute.lnk");
    wchar_t *wide = mute_wide(path);
    free(path);
    free(folder);
    free(appdata);
    return wide;
}

/* The Start Menu entry opens Settings. The program works without it, so a
   failure here is not an error. */
static void create_shortcut(void)
{
    wchar_t *link = shortcut_path(true), *program = installed_program();
    char *directory = mute_setup_application_dir();
    wchar_t *folder = mute_wide(directory);
    HRESULT started = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IShellLinkW *shell = NULL;
    if (link && SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&shell))) {
        IShellLinkW_SetPath(shell, program);
        IShellLinkW_SetArguments(shell, L"settings");
        IShellLinkW_SetWorkingDirectory(shell, folder);
        IShellLinkW_SetDescription(shell, L"Mute: offline profanity filter");
        IPersistFile *file = NULL;
        if (SUCCEEDED(IShellLinkW_QueryInterface(shell, &IID_IPersistFile, (void **)&file))) {
            IPersistFile_Save(file, link, TRUE);
            IPersistFile_Release(file);
        }
        IShellLinkW_Release(shell);
    }
    if (SUCCEEDED(started))
        CoUninitialize();
    free(folder);
    free(directory);
    free(program);
    free(link);
}

int mute_setup_install(mute_buffer *out, mute_buffer *err)
{
    (void)out;
    if (needs_update()) {
        if (mute_guard_running()) {
            mute_buffer_text(err, "A different version of Mute is running. Stop filtering first, then click Start in "
                                  "this new copy to install the update.\n");
            return 1;
        }
        char *directory = mute_setup_application_dir();
        bool made = mute_directory_create(directory);
        free(directory);
        wchar_t *self = mute_self_path(), *installed = installed_program();
        /* Copied beside its final name and moved into place, so that a settings
           window still open from the old copy cannot leave half a program. */
        size_t length = wcslen(installed);
        wchar_t *staged = mute_alloc((length + 8) * sizeof(wchar_t));
        memcpy(staged, installed, length * sizeof(wchar_t));
        memcpy(staged + length, L".update", 8 * sizeof(wchar_t));
        bool copied = made && CopyFileW(self, staged, FALSE)
                      && MoveFileExW(staged, installed, MOVEFILE_REPLACE_EXISTING);
        DeleteFileW(staged);
        free(staged);
        free(installed);
        free(self);
        if (!copied) {
            mute_buffer_text(err, "Close any other installed Mute windows, then click Start in this new copy again to "
                                  "finish the update.\n");
            return 1;
        }
    }
    char *lists = mute_wordlist_dir();
    mute_directory_create(lists);
    free(lists);
    create_shortcut();
    return 0;
}

static bool wait_until(bool (*condition)(void), bool wanted, DWORD milliseconds)
{
    ULONGLONG deadline = GetTickCount64() + milliseconds;
    while (condition() != wanted) {
        if (GetTickCount64() >= deadline)
            return false;
        Sleep(50);
    }
    return true;
}

static bool start_guard(void)
{
    wchar_t *program = installed_program(), command[MAX_PATH + 32];
    wsprintfW(command, L"\"%s\" engine", program);
    STARTUPINFOW startup_info = {.cb = sizeof(startup_info)};
    PROCESS_INFORMATION process;
    bool started = CreateProcessW(program, command, NULL, NULL, FALSE, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, NULL,
                                  NULL, &startup_info, &process) != 0;
    if (started) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    free(program);
    return started;
}

static bool save_enabled(bool enabled, mute_buffer *err)
{
    mute_settings settings;
    mute_settings_load(&settings);
    settings.enabled = enabled;
    if (enabled)
        settings.paused_until = 0;
    bool saved = mute_settings_save(&settings);
    mute_settings_free(&settings);
    if (!saved)
        mute_buffer_text(err, "Could not save the settings.\n");
    return saved;
}

int mute_setup_enable(mute_buffer *out, mute_buffer *err)
{
    if (needs_update()) {
        int status = mute_setup_install(out, err);
        if (status)
            return status;
    }
    if (!save_enabled(true, err))
        return 1;
    mute_guard_refresh();
    startup(true);
    if (!mute_guard_running())
        start_guard();
    if (!wait_until(mute_guard_ready, true, 3000)) {
        mute_buffer_text(err, "The keyboard and mouse guard did not become ready. Stop filtering and try Start again; "
                              "run Mute.exe doctor for details.\n");
        return 1;
    }
    mute_buffer_text(out, "Mute is running in the background and will start when you sign in. You can close Settings.\n");
    return 0;
}

int mute_setup_disable(mute_buffer *out, mute_buffer *err)
{
    if (!save_enabled(false, err))
        return 1;
    mute_guard_refresh();
    startup(false);
    if (mute_guard_running()) {
        if (!mute_guard_stop()) {
            mute_buffer_text(err, "Filtering is disabled in settings, but the background process could not be asked to "
                                  "stop. Run Mute.exe doctor before restarting it.\n");
            return 1;
        }
        if (!wait_until(mute_guard_running, false, 3000)) {
            mute_buffer_text(err, "Filtering is disabled in settings, but the background process has not stopped yet. "
                                  "Wait before starting it again; run Mute.exe doctor for details.\n");
            return 1;
        }
    }
    mute_buffer_text(out, "Mute is disabled; automatic startup has been removed.\n");
    return 0;
}

int mute_setup_uninstall(mute_buffer *out, mute_buffer *err)
{
    int status = mute_setup_disable(out, err);
    if (status)
        return status;
    wait_until(mute_guard_running, false, 3000);
    /* Windows cannot delete a program that is running: when this is the
       installed copy itself, say exactly what is left to remove. */
    wchar_t *installed = installed_program();
    char *directory = mute_setup_application_dir();
    wchar_t *folder = mute_wide(directory);
    bool removed = (DeleteFileW(installed) || GetLastError() == ERROR_FILE_NOT_FOUND
                    || GetLastError() == ERROR_PATH_NOT_FOUND)
                   && (RemoveDirectoryW(folder) || GetLastError() == ERROR_FILE_NOT_FOUND
                       || GetLastError() == ERROR_PATH_NOT_FOUND);
    if (!removed)
        mute_buffer_format(out, "The filter is stopped. Close this window, then delete %s to finish removing the app.\n",
                           directory);
    free(folder);
    free(directory);
    free(installed);
    wchar_t *link = shortcut_path(false);
    if (link)
        DeleteFileW(link);
    free(link);
    mute_buffer_text(out, "Your settings and dictionaries have been kept.\n");
    return 0;
}

int mute_setup_doctor(mute_buffer *out)
{
    bool running = mute_guard_running(), ready = mute_guard_ready();
    mute_settings settings;
    mute_settings_load(&settings);
    char *directory = mute_wordlist_dir();
    mute_buffer_format(out, "Mute %s\nBackground engine: %s\nKeyboard and mouse hooks: %s\nChecking enabled: %s\n",
                       MUTE_VERSION, running ? "running" : "not running", ready ? "ready" : "not ready",
                       settings.enabled ? "yes" : "no");
    if (settings.enabled && settings.paused_until > mute_wall_clock())
        mute_buffer_text(out, "Paused: yes\n");
    mute_buffer_format(out, "Dictionaries: %s\n", directory);
    mute_wordlists *lists = mute_wordlists_new(directory);
    size_t problems = mute_wordlists_reload(lists);
    for (size_t index = 0; index < problems; index++)
        mute_buffer_format(out, "  %s\n", mute_wordlists_error(lists, index));
    mute_wordlists_free(lists);
    mute_buffer_text(out, "Check typing in each application separately: a program running as administrator, or one "
                          "that draws its own password field, behaves differently.\n");
    free(directory);
    mute_settings_free(&settings);
    return ready ? 0 : 1;
}
