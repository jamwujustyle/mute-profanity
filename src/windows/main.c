/* Mute.exe: the settings window when opened, the guard when Windows starts
   it at sign-in, and the terminal command otherwise. One small program
   instead of three, so that the download is a single file. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"

#include <shellapi.h>

#include "../core/commands.h"
#include "../core/config.h"
#include "../core/files.h"
#include "../core/matcher.h"
#include "../core/unicode.h"
#include "../core/version.h"

static const char USAGE[] = "usage: Mute.exe [-h] [--reset] [--version] [command]\n";

static const char HELP[] =
    "\n"
    "Mute \xE2\x80\x94 offline Russian/English profanity filter\n"
    "\n"
    "options:\n"
    "  -h, --help  show this help message and exit\n"
    "  --reset     with stats: delete the counters\n"
    "  --version   show program's version number and exit\n"
    "\n"
    "commands:\n"
    "  settings            open Settings (the default)\n"
    "  status              show whether the guard is active\n"
    "  on, off             start or stop filtering in the background\n"
    "  pause [MINUTES]     pause filtering; resume ends the pause\n"
    "  check WORD          say what the current rules do with a word\n"
    "  allow WORD...       never block these words\n"
    "  block WORD...       always block these words\n"
    "  forget WORD...      remove words from both personal lists\n"
    "  words               list the allowed and blocked words\n"
    "  stats [--reset]     show or reset the reaction counters\n"
    "  doctor              print diagnostics\n"
    "  install, uninstall  add or remove the app for this user\n";

int mute_window_dpi(HWND window)
{
    /* GetDpiForWindow arrived with Windows 10 1607; older systems report one DPI for every screen. */
    typedef UINT(WINAPI *dpi_for_window)(HWND);
    static dpi_for_window function;
    static bool looked;
    if (!looked) {
        looked = true;
        HMODULE user = GetModuleHandleW(L"user32.dll");
        if (user)
            function = (dpi_for_window)(void (*)(void))GetProcAddress(user, "GetDpiForWindow");
    }
    int dpi = function && window ? (int)function(window) : 0;
    if (!dpi) {
        HDC screen = GetDC(NULL);
        dpi = GetDeviceCaps(screen, LOGPIXELSY);
        ReleaseDC(NULL, screen);
    }
    return dpi > 0 ? dpi : 96;
}

/* ---- standard output for a program without a console of its own ---- */

static bool usable(HANDLE handle) { return handle && handle != INVALID_HANDLE_VALUE && GetFileType(handle) != FILE_TYPE_UNKNOWN; }

static void write_out(HANDLE handle, const mute_buffer *text)
{
    if (!usable(handle) || !text->length)
        return;
    DWORD mode, written;
    if (GetConsoleMode(handle, &mode)) {
        wchar_t *wide = mute_wide(text->data);
        WriteConsoleW(handle, wide, (DWORD)wcslen(wide), &written, NULL);
        free(wide);
    } else {
        WriteFile(handle, text->data, (DWORD)text->length, &written, NULL);
    }
}

/* Print what a command said. Returns false when there is nowhere to print:
   the program was started from the desktop, not from a terminal. */
static bool print(const mute_buffer *out, const mute_buffer *err)
{
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE), error = GetStdHandle(STD_ERROR_HANDLE);
    HANDLE console = INVALID_HANDLE_VALUE;
    if ((!usable(output) || !usable(error)) && AttachConsole(ATTACH_PARENT_PROCESS)) {
        console = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              OPEN_EXISTING, 0, NULL);
        if (usable(console)) {
            /* The terminal has already drawn its next prompt: start below it. */
            DWORD written;
            WriteConsoleW(console, L"\n", 1, &written, NULL);
        }
        if (!usable(output))
            output = console;
        if (!usable(error))
            error = console;
    }
    bool printed = usable(output) || usable(error);
    write_out(error, err);
    write_out(output, out);
    if (usable(console))
        CloseHandle(console);
    return printed;
}

/* Print what a command said and return its status. With `show_box`, a
   program that has no terminal shows it in a window instead; only the
   diagnostics do that, so that no command ever waits for a click. */
static int finish(int status, mute_buffer *out, mute_buffer *err, bool show_box)
{
    if (!print(out, err) && show_box && (out->length || err->length)) {
        mute_buffer all = {0};
        if (err->length)
            mute_buffer_text(&all, err->data);
        if (out->length)
            mute_buffer_text(&all, out->data);
        wchar_t *wide = mute_wide(all.data);
        MessageBoxW(NULL, wide, L"Mute", MB_OK | (status ? MB_ICONWARNING : MB_ICONINFORMATION));
        free(wide);
        mute_buffer_free(&all);
    }
    mute_buffer_free(out);
    mute_buffer_free(err);
    return status;
}

static int command_status(mute_buffer *out)
{
    mute_settings settings;
    mute_settings_load(&settings);
    if (!settings.enabled) {
        mute_buffer_text(out, "Profanity filter: off\n");
    } else if (settings.paused_until > mute_wall_clock()) {
        char until[6];
        mute_clock_text(settings.paused_until, until);
        mute_buffer_format(out, "Profanity filter: paused until %s\n", until);
    } else {
        mute_buffer_text(out, mute_guard_ready() ? "Profanity filter: on\n"
                                                 : "Profanity filter: off (background input guard is not active)\n");
    }
    mute_settings_free(&settings);
    return 0;
}

static int usage_error(mute_buffer *err, const char *message, const char *detail)
{
    mute_buffer_format(err, "%sMute.exe: error: %s%s\n", USAGE, message, detail ? detail : "");
    return 2;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR line, int show)
{
    (void)previous;
    (void)line;
    (void)show;
    int wide_count = 0;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &wide_count);
    char **arguments = mute_alloc(((size_t)wide_count + 1) * sizeof(char *));
    const char *command = NULL;
    int count = 0;
    bool reset = false, options = true;
    mute_buffer out = {0}, err = {0};
    for (int index = 1; wide && index < wide_count; index++) {
        char *argument = mute_narrow(wide[index]);
        if (options && !strcmp(argument, "--")) {
            options = false;
        } else if (options && (!strcmp(argument, "-h") || !strcmp(argument, "--help"))) {
            mute_buffer_text(&out, USAGE);
            mute_buffer_text(&out, HELP);
            return finish(0, &out, &err, false);
        } else if (options && !strcmp(argument, "--version")) {
            mute_buffer_format(&out, "Mute %s\n", MUTE_VERSION);
            return finish(0, &out, &err, false);
        } else if (options && !strcmp(argument, "--reset")) {
            reset = true;
        } else if (options && !strcmp(argument, "--intervention") && index + 1 < wide_count) {
            /* The cooldown screen on its own, to look at it. */
            double seconds = _wtof(wide[index + 1]);
            return mute_overlay_preview(instance, isfinite(seconds) ? seconds : 0);
        } else if (options && argument[0] == '-' && argument[1]) {
            return finish(usage_error(&err, "unrecognized arguments: ", argument), &out, &err, false);
        } else if (!command) {
            command = argument;
        } else {
            arguments[count++] = argument;
        }
    }
    if (!command)
        command = "settings";
    static const char *const OWN[] = {"settings", "engine", "status", "on", "enable", "off", "disable", "doctor",
                                      "install", "uninstall"};
    bool known = mute_command_shared(command);
    for (size_t index = 0; index < sizeof(OWN) / sizeof(OWN[0]); index++)
        known = known || !strcmp(command, OWN[index]);
    if (!known) {
        mute_buffer_format(&err, "%sMute.exe: error: argument command: invalid choice: '%s' (try --help)\n", USAGE, command);
        return finish(2, &out, &err, false);
    }
    if (count && !mute_command_takes_words(command)) {
        mute_buffer_format(&err, "%sMute.exe: error: %s takes no further arguments\n", USAGE, command);
        return finish(2, &out, &err, false);
    }
    if (reset && strcmp(command, "stats"))
        return finish(usage_error(&err, "--reset belongs to the stats command", NULL), &out, &err, false);

    if (!strcmp(command, "settings"))
        return mute_settings_window(instance);
    if (!strcmp(command, "engine"))
        return finish(mute_guard_run(instance, &err), &out, &err, false);
    int status;
    if (!strcmp(command, "status")) {
        status = command_status(&out);
    } else if (!strcmp(command, "on") || !strcmp(command, "enable")) {
        status = mute_setup_enable(&out, &err);
    } else if (!strcmp(command, "off") || !strcmp(command, "disable")) {
        status = mute_setup_disable(&out, &err);
    } else if (!strcmp(command, "install")) {
        status = mute_setup_install(&out, &err);
    } else if (!strcmp(command, "uninstall")) {
        status = mute_setup_uninstall(&out, &err);
    } else if (!strcmp(command, "doctor")) {
        /* Opened from the desktop there is no terminal to print to: show the report in a window. */
        return finish(mute_setup_doctor(&out), &out, &err, true);
    } else {
        mute_command_io io = {.program = MUTE_PROGRAM};
        status = mute_command_run(&io, command, count, arguments, reset);
        /* A running guard reads the change now, not at the next typed word. */
        if (io.changed)
            mute_guard_refresh();
        out = io.out;
        err = io.err;
    }
    return finish(status, &out, &err, false);
}
