/* Drives the real Mute.exe on a Windows desktop: types and clicks into a
   window of its own while the guard runs, and works the settings window
   through its controls.

   It sends keys and mouse presses to the desktop it runs on, and installs and
   removes Mute for the current account. Run it only in a throwaway session (a
   CI machine, a private Wine prefix): it refuses to start unless
   MUTE_PROBE_SANDBOX=1 says so. Settings live in a fresh temporary folder.

   Usage: mute-probe.exe PATH\TO\Mute.exe

   The guard is started with MUTE_TEST_JUDGE_INJECTED=1, which makes it treat
   the keys this program sends as typed ones. The last section starts it
   without that and confirms that sent keys are then left alone. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <commctrl.h>
#define PSAPI_VERSION 2   /* the memory figures come from kernel32 itself */
#include <psapi.h>

#include "../../src/core/config.h"
#include "../../src/core/files.h"
#include "../../src/core/matcher.h"
#include "../../src/core/stats.h"
#include "../../src/core/unicode.h"
#include "../../src/windows/app.h"

static int checks, failures;

#define CHECK(condition) \
    do { \
        checks++; \
        if (!(condition)) { \
            failures++; \
            printf("  FAILED line %d: %s\n", __LINE__, #condition); \
            fflush(stdout); \
        } \
    } while (0)

enum { ID_EDIT = 1, ID_PASSWORD, ID_BUTTON };

static HWND window, edit, password, button;
static int clicks;
static wchar_t program[MAX_PATH];
static HANDLE guard_process;

static void section(const char *name)
{
    printf("%s\n", name);
    fflush(stdout);
}

/* ---- the desktop ---- */

static void pump(DWORD milliseconds)
{
    ULONGLONG until = GetTickCount64() + milliseconds;
    for (;;) {
        MSG message;
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (GetTickCount64() >= until)
            return;
        Sleep(5);
    }
}

static bool wait_for(bool (*condition)(void), bool wanted, DWORD milliseconds)
{
    ULONGLONG until = GetTickCount64() + milliseconds;
    while (condition() != wanted) {
        if (GetTickCount64() >= until)
            return false;
        pump(20);
    }
    return true;
}

static void send_key(WORD key, bool down)
{
    INPUT input = {.type = INPUT_KEYBOARD};
    input.ki.wVk = key;
    input.ki.wScan = (WORD)MapVirtualKeyW(key, MAPVK_VK_TO_VSC);
    input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    SendInput(1, &input, sizeof(input));
}

static void press(WORD key)
{
    send_key(key, true);
    pump(15);
    send_key(key, false);
    pump(35);
}

/* Type text as key presses of the current keyboard layout. */
static void type(const wchar_t *text)
{
    HKL layout = GetKeyboardLayout(0);
    for (; *text; text++) {
        SHORT found = VkKeyScanExW(*text, layout);
        if (found == -1) {
            printf("  the keyboard layout has no key for U+%04X\n", (unsigned)*text);
            failures++;
            continue;
        }
        bool shift = (found >> 8) & 1;
        if (shift)
            send_key(VK_SHIFT, true);
        press((WORD)(found & 0xFF));
        if (shift)
            send_key(VK_SHIFT, false);
    }
    pump(120);
}

static void click(HWND target)
{
    RECT area;
    GetWindowRect(target, &area);
    SetCursorPos((area.left + area.right) / 2, (area.top + area.bottom) / 2);
    pump(40);
    INPUT input = {.type = INPUT_MOUSE};
    input.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    SendInput(1, &input, sizeof(input));
    pump(30);
    input.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    SendInput(1, &input, sizeof(input));
    pump(150);
}

static const wchar_t *text_of(HWND control)
{
    static wchar_t text[4096];
    text[0] = L'\0';
    SendMessageW(control, WM_GETTEXT, 4096, (LPARAM)text);
    return text;
}

static bool shows(HWND control, const wchar_t *expected)
{
    const wchar_t *text = text_of(control);
    if (!wcscmp(text, expected))
        return true;
    printf("  the field holds %d characters where %d were expected\n", (int)wcslen(text), (int)wcslen(expected));
    return false;
}

static void clear_field(HWND control)
{
    SetWindowTextW(control, L"");
    SetFocus(control);
    pump(60);
}

static LRESULT CALLBACK procedure(HWND handle, UINT message, WPARAM wide, LPARAM value)
{
    if (message == WM_COMMAND && LOWORD(wide) == ID_BUTTON && HIWORD(wide) == BN_CLICKED)
        clicks++;
    if (message == WM_DESTROY)
        PostQuitMessage(0);
    return DefWindowProcW(handle, message, wide, value);
}

static bool to_front(HWND target)
{
    for (int attempt = 0; attempt < 5 && GetForegroundWindow() != target; attempt++) {
        /* A tap of Alt lets a background process claim the foreground. */
        send_key(VK_MENU, true);
        send_key(VK_MENU, false);
        SetForegroundWindow(target);
        BringWindowToTop(target);
        pump(150);
    }
    return GetForegroundWindow() == target;
}

/* ---- Mute itself ---- */

static bool cooldown_showing(void)
{
    HWND screen = FindWindowW(MUTE_COOLDOWN_CLASS, NULL);
    return screen && IsWindowVisible(screen);
}

static bool guard_running(void)
{
    HANDLE mutex = OpenMutexW(SYNCHRONIZE, FALSE, MUTE_MUTEX_NAME);
    if (mutex)
        CloseHandle(mutex);
    return mutex != NULL;
}

static bool guard_ready(void)
{
    HANDLE event = guard_running() ? OpenEventW(SYNCHRONIZE, FALSE, MUTE_READY_EVENT) : NULL;
    bool ready = event && WaitForSingleObject(event, 0) == WAIT_OBJECT_0;
    if (event)
        CloseHandle(event);
    return ready;
}

static bool set_event(const wchar_t *name)
{
    HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
    bool sent = event && SetEvent(event);
    if (event)
        CloseHandle(event);
    return sent;
}

static HANDLE start(const wchar_t *arguments)
{
    wchar_t command[2 * MAX_PATH];
    _snwprintf(command, 2 * MAX_PATH, L"\"%ls\" %ls", program, arguments);
    STARTUPINFOW info = {.cb = sizeof(info)};
    PROCESS_INFORMATION process;
    if (!CreateProcessW(program, command, NULL, NULL, FALSE, 0, NULL, NULL, &info, &process))
        return NULL;
    CloseHandle(process.hThread);
    return process.hProcess;
}

static char said[4096];   /* what the last command printed */

/* Run a command of Mute.exe to its end; the exit status, or -1. What it
   printed is kept in `said`. */
static int run(const wchar_t *arguments)
{
    said[0] = '\0';
    wchar_t folder[MAX_PATH], capture[MAX_PATH], command[2 * MAX_PATH];
    GetTempPathW(MAX_PATH, folder);
    _snwprintf(capture, MAX_PATH, L"%lsmute-probe-output-%lu.txt", folder, (unsigned long)GetCurrentProcessId());
    SECURITY_ATTRIBUTES inherit = {sizeof(inherit), NULL, TRUE};
    HANDLE file = CreateFileW(capture, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return -1;
    _snwprintf(command, 2 * MAX_PATH, L"\"%ls\" %ls", program, arguments);
    STARTUPINFOW info = {.cb = sizeof(info), .dwFlags = STARTF_USESTDHANDLES, .hStdOutput = file, .hStdError = file};
    PROCESS_INFORMATION process;
    DWORD status = (DWORD)-1;
    if (CreateProcessW(program, command, NULL, NULL, TRUE, 0, NULL, NULL, &info, &process)) {
        CloseHandle(process.hThread);
        ULONGLONG until = GetTickCount64() + 20000;
        while (WaitForSingleObject(process.hProcess, 20) == WAIT_TIMEOUT && GetTickCount64() < until)
            pump(10);
        GetExitCodeProcess(process.hProcess, &status);
        if (status == STILL_ACTIVE) {
            TerminateProcess(process.hProcess, 1);
            status = (DWORD)-1;
        }
        CloseHandle(process.hProcess);
        DWORD got = 0;
        SetFilePointer(file, 0, NULL, FILE_BEGIN);
        if (ReadFile(file, said, sizeof(said) - 1, &got, NULL))
            said[got] = '\0';
    }
    CloseHandle(file);
    DeleteFileW(capture);
    return (int)status;
}

static bool says(const char *expected)
{
    if (!strcmp(said, expected))
        return true;
    printf("  the command printed %d bytes where %d were expected\n", (int)strlen(said), (int)strlen(expected));
    return false;
}

static bool start_guard(bool judge_injected)
{
    SetEnvironmentVariableW(L"MUTE_TEST_JUDGE_INJECTED", judge_injected ? L"1" : NULL);
    guard_process = start(L"engine");
    return guard_process && wait_for(guard_ready, true, 8000);
}

static bool stop_guard(void)
{
    bool asked = set_event(MUTE_STOP_EVENT);
    bool ended = guard_process && WaitForSingleObject(guard_process, 5000) == WAIT_OBJECT_0;
    if (guard_process) {
        if (!ended)
            TerminateProcess(guard_process, 1);
        CloseHandle(guard_process);
        guard_process = NULL;
    }
    return asked && ended && !guard_running();
}

/* Change the saved settings and have the running guard read them. */
static void change_settings(void (*change)(mute_settings *))
{
    mute_settings settings;
    mute_settings_load(&settings);
    change(&settings);
    CHECK(mute_settings_save(&settings));
    mute_settings_free(&settings);
    set_event(MUTE_RELOAD_EVENT);
    pump(400);
}

static void quick_cooldown(mute_settings *settings)
{
    settings->cooldown_seconds = 3;
    settings->escalate = false;
    settings->beep = false;
}

static void no_erase(mute_settings *settings) { settings->erase_blocked = false; }
static void with_erase(mute_settings *settings) { settings->erase_blocked = true; }
static void russian_interface(mute_settings *settings) { strcpy(settings->ui_language, "ru"); }
static void english_interface(mute_settings *settings) { strcpy(settings->ui_language, "en"); }

static double paused_until(void)
{
    mute_settings settings;
    mute_settings_load(&settings);
    double until = settings.paused_until;
    mute_settings_free(&settings);
    return until;
}

static bool is_paused(void) { return paused_until() > mute_wall_clock(); }

static long reactions_counted(void)
{
    mute_stats_summary summary;
    mute_stats_summary_for(mute_day_today(), &summary);
    return summary.total;
}

/* Expect a cooldown to be on screen, and wait until it has ended. */
static void expect_cooldown(void)
{
    CHECK(wait_for(cooldown_showing, true, 2000));
    CHECK(wait_for(cooldown_showing, false, 8000));
    pump(200);
}

/* The processor time a program has used so far, in milliseconds. */
static double processor_time(HANDLE process)
{
    FILETIME created, ended, kernel, user;
    if (!GetProcessTimes(process, &created, &ended, &kernel, &user))
        return 0;
    ULARGE_INTEGER inside = {.LowPart = kernel.dwLowDateTime, .HighPart = kernel.dwHighDateTime},
                   own = {.LowPart = user.dwLowDateTime, .HighPart = user.dwHighDateTime};
    return (double)(inside.QuadPart + own.QuadPart) / 10000.0;
}

/* Print what a running program holds, and return its own memory in KB (0 when it cannot be read). */
static unsigned long report_memory(const char *what, HANDLE process)
{
    PROCESS_MEMORY_COUNTERS_EX counters = {.cb = sizeof(counters)};
    if (!process || !GetProcessMemoryInfo(process, (PROCESS_MEMORY_COUNTERS *)&counters, sizeof(counters)))
        return 0;
    printf("  %s: %lu KB of its own memory, %lu KB in use with the system libraries it shares\n", what,
           (unsigned long)(counters.PrivateUsage / 1024), (unsigned long)(counters.WorkingSetSize / 1024));
    return (unsigned long)(counters.PrivateUsage / 1024);
}

/* ---- the guard ---- */

static void test_guard(void)
{
    section("guard: ordinary typing passes");
    CHECK(start_guard(true));
    clear_field(edit);
    type(L"hello assume 455 class ");
    CHECK(shows(edit, L"hello assume 455 class "));
    CHECK(!cooldown_showing() && reactions_counted() == 0);

    section("guard: it stays small and idle while nothing is typed");
    unsigned long own = report_memory("the guard", guard_process);
    double idle_from = processor_time(guard_process);
    Sleep(3000);   /* no pumping: nothing reaches the desktop meanwhile */
    double used = processor_time(guard_process) - idle_from;
    printf("  the guard used %.1f ms of processor time in 3 idle seconds\n", used);
    if (!own)
        puts("  this system does not report a program's own memory (Wine does not)");
    CHECK(own < 24 * 1024);
    CHECK(used < 200);

    section("guard: a swear word loses its last key and its typed letters");
    clear_field(edit);
    type(L"say fuc");
    CHECK(shows(edit, L"say fuc"));
    type(L"k");
    CHECK(shows(edit, L"say "));
    CHECK(wait_for(cooldown_showing, true, 2000));
    HWND screen = FindWindowW(MUTE_COOLDOWN_CLASS, NULL);
    CHECK(screen && (GetWindowLongPtrW(screen, GWL_EXSTYLE) & WS_EX_NOACTIVATE) && GetForegroundWindow() == window);

    section("guard: keys and mouse presses are withheld during the cooldown");
    type(L"abc ");
    CHECK(shows(edit, L"say "));
    int before = clicks;
    click(button);
    CHECK(clicks == before);
    CHECK(wait_for(cooldown_showing, false, 8000));
    pump(200);
    SetFocus(edit);
    SendMessageW(edit, EM_SETSEL, 4, 4);
    type(L"ok");
    CHECK(shows(edit, L"say ok"));
    click(button);
    CHECK(clicks == before + 1);
    CHECK(reactions_counted() == 1);

    section("guard: an ambiguous word is judged when it ends");
    clear_field(edit);
    type(L"ass");
    CHECK(shows(edit, L"ass") && !cooldown_showing());
    type(L" ");
    CHECK(shows(edit, L""));
    expect_cooldown();

    section("guard: a mouse press ends the word before it can reach a button");
    clear_field(edit);
    type(L"ass");
    before = clicks;
    click(button);
    CHECK(clicks == before);
    CHECK(shows(edit, L""));
    expect_cooldown();
    CHECK(reactions_counted() == 3);

    section("guard: a password field is not judged");
    clear_field(password);
    type(L"fuck ");
    CHECK(shows(password, L"fuck ") && !cooldown_showing());

    section("guard: with erasing off the word is blocked and left alone");
    change_settings(no_erase);
    clear_field(edit);
    type(L"fuck");
    CHECK(shows(edit, L"fuc"));
    expect_cooldown();
    change_settings(with_erase);

    section("guard: no key skips the cooldown or pauses the filter");
    /* Ctrl+Shift+F12 used to do both. */
    clear_field(edit);
    type(L"fuck");
    CHECK(shows(edit, L"") && wait_for(cooldown_showing, true, 2000));
    send_key(VK_CONTROL, true);
    send_key(VK_SHIFT, true);
    press(VK_F12);
    send_key(VK_SHIFT, false);
    send_key(VK_CONTROL, false);
    pump(300);
    CHECK(cooldown_showing() && !is_paused());
    expect_cooldown();
    CHECK(reactions_counted() == 5);
    send_key(VK_CONTROL, true);
    send_key(VK_SHIFT, true);
    press(VK_F12);
    send_key(VK_SHIFT, false);
    send_key(VK_CONTROL, false);
    pump(300);
    CHECK(!is_paused());
    clear_field(edit);
    type(L"fuck");
    CHECK(shows(edit, L""));
    expect_cooldown();
    CHECK(reactions_counted() == 6);

    section("guard: a pause from the command ends a cooldown that is running, and resume ends the pause");
    clear_field(edit);
    type(L"fuck");
    CHECK(wait_for(cooldown_showing, true, 2000));
    CHECK(run(L"pause 1") == 0 && says("Profanity filter: paused for 1 minute\n") && is_paused());
    CHECK(wait_for(cooldown_showing, false, 1500));
    type(L"fuck ");
    CHECK(shows(edit, L"fuck ") && !cooldown_showing());
    CHECK(run(L"resume") == 0 && says("Profanity filter: pause ended\n") && !is_paused());
    pump(400);
    clear_field(edit);
    type(L"fuck");
    CHECK(shows(edit, L""));
    expect_cooldown();

    section("guard: Russian typed on a Russian keyboard layout");
    HKL english = GetKeyboardLayout(0), russian = LoadKeyboardLayoutW(L"00000419", KLF_ACTIVATE);
    pump(200);
    if (!russian || GetKeyboardLayout(0) != russian || VkKeyScanExW(L'\x0431', russian) == -1) {
        puts("  skipped: this system has no Russian keyboard layout to switch to");
    } else {
        clear_field(edit);
        type(L"\x043F\x0440\x0438\x0432\x0435\x0442 \x0441\x0435\x0431\x044F ");   /* ordinary words */
        CHECK(shows(edit, L"\x043F\x0440\x0438\x0432\x0435\x0442 \x0441\x0435\x0431\x044F "));
        CHECK(!cooldown_showing());
        clear_field(edit);
        type(L"\x0431\x043B\x044F\x0434\x044C ");   /* a swear word and a space */
        CHECK(shows(edit, L""));
        expect_cooldown();
    }
    ActivateKeyboardLayout(english, 0);
    pump(200);

    section("guard: status and stopping");
    CHECK(run(L"status") == 0 && says("Profanity filter: on\n"));
    CHECK(run(L"doctor") == 0 && strstr(said, "Keyboard and mouse hooks: ready\n"));
    CHECK(run(L"check assume") == 0 && says("Allowed.\n"));
    CHECK(run(L"check fuck") == 1 && says("Blocked immediately (English profanity).\n"));
    CHECK(run(L"bogus") == 2 && strstr(said, "invalid choice: 'bogus'"));
    CHECK(stop_guard());
    CHECK(run(L"doctor") == 1 && strstr(said, "Background engine: not running\n"));
    CHECK(run(L"status") == 0 && says("Profanity filter: off (background input guard is not active)\n"));
    clear_field(edit);
    type(L"fuck ");
    CHECK(shows(edit, L"fuck "));

    section("guard: keys sent by a program are not judged in ordinary use");
    CHECK(start_guard(false));
    clear_field(edit);
    type(L"fuck ");
    CHECK(shows(edit, L"fuck ") && !cooldown_showing());
    CHECK(stop_guard());
}

/* ---- the settings window ---- */

static HWND settings_window;

static bool settings_open(void)
{
    settings_window = FindWindowW(MUTE_SETTINGS_CLASS, NULL);
    return settings_window && IsWindowVisible(settings_window);
}

typedef struct {
    int id;
    HWND found;
} child_request;

static BOOL CALLBACK find_child(HWND child, LPARAM wanted)
{
    child_request *request = (child_request *)wanted;
    if (GetDlgCtrlID(child) != request->id)
        return TRUE;
    request->found = child;
    return FALSE;
}

/* A control of the settings window by its number, on whichever page it is. */
static HWND part(int id)
{
    child_request request = {id, NULL};
    EnumChildWindows(settings_window, find_child, (LPARAM)&request);
    return request.found;
}

static void set_field(int id, const wchar_t *text) { SendMessageW(part(id), WM_SETTEXT, 0, (LPARAM)text); }
static void push(int id)
{
    SendMessageW(part(id), BM_CLICK, 0, 0);
    pump(250);
}

static bool message_is(int id, const wchar_t *expected) { return !wcscmp(text_of(part(id)), expected); }

static bool run_key_set(void)
{
    wchar_t value[2 * MAX_PATH];
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"MuteProfanity",
                        RRF_RT_REG_SZ, NULL, value, &size) == ERROR_SUCCESS && wcsstr(value, L"\" engine");
}

static bool installed_copy_exists(void)
{
    char *directory = mute_config_dir(), *path = mute_path_join(directory, "application\\Mute.exe");
    bool exists = mute_file_exists(path);
    free(path);
    free(directory);
    return exists;
}

static bool buttons_enabled(void) { return IsWindowEnabled(part(MUTE_ID_START)) != 0; }

static HANDLE open_settings(void)
{
    HANDLE process = start(L"settings");
    CHECK(process && wait_for(settings_open, true, 8000));
    pump(300);
    return process;
}

static void close_settings(HANDLE process)
{
    PostMessageW(settings_window, WM_CLOSE, 0, 0);
    CHECK(process && WaitForSingleObject(process, 5000) == WAIT_OBJECT_0);
    if (process)
        CloseHandle(process);
    pump(100);
}

/* Every control exists and lies inside the page or the window that holds it. */
static void controls_fit(void)
{
    static const int IDS[] = {MUTE_ID_TABS, MUTE_ID_STATUS, MUTE_ID_START, MUTE_ID_STOP, MUTE_ID_MESSAGE, MUTE_ID_PAUSE,
                              MUTE_ID_RESUME, MUTE_ID_SAVE, MUTE_ID_ENABLED, MUTE_ID_INSTANT, MUTE_ID_ERASE,
                              MUTE_ID_ESCALATE, MUTE_ID_BEEP, MUTE_ID_FILTER_RU, MUTE_ID_FILTER_EN, MUTE_ID_ABBREVIATIONS,
                              MUTE_ID_TRACK_STATS, MUTE_ID_COOLDOWN, MUTE_ID_PAUSE_MINUTES, MUTE_ID_ALLOW, MUTE_ID_EXTRA,
                              MUTE_ID_LANGUAGE, MUTE_ID_TEST_WORD, MUTE_ID_TEST_BUTTON, MUTE_ID_TEST_RESULT,
                              MUTE_ID_STATS_SUMMARY, MUTE_ID_STATS_RESET, MUTE_ID_OPEN_DICTIONARIES};
    RECT outer;
    GetClientRect(settings_window, &outer);
    MapWindowPoints(settings_window, NULL, (POINT *)&outer, 2);
    for (size_t index = 0; index < sizeof(IDS) / sizeof(IDS[0]); index++) {
        HWND control = part(IDS[index]);
        checks++;
        if (!control) {
            failures++;
            printf("  control %d is missing\n", IDS[index]);
            continue;
        }
        RECT area, holder = outer;
        HWND parent = GetParent(control);
        GetWindowRect(control, &area);
        if (parent != settings_window)
            GetWindowRect(parent, &holder);   /* a page of the tabs */
        if (area.left < holder.left || area.right > holder.right || area.top < holder.top || area.bottom > holder.bottom
            || holder.left < outer.left || holder.top < outer.top || holder.right > outer.right
            || holder.bottom > outer.bottom) {
            failures++;
            printf("  control %d reaches outside its window\n", IDS[index]);
        }
    }
}

static void test_settings(void)
{
    section("settings: the window opens with every control");
    HANDLE process = open_settings();
    report_memory("the settings window", process);
    CHECK(message_is(MUTE_ID_SAVE, L"Save") && message_is(MUTE_ID_COOLDOWN, L"3"));
    CHECK(message_is(MUTE_ID_STATUS, L"The background process is not running. Click Start in background."));
    CHECK(message_is(MUTE_ID_PAUSE, L"Pause 5 min"));
    controls_fit();
    /* The whole window is on the screen, clear of the taskbar. */
    RECT work, before_scaling, after_scaling, suggested = {30, 30, 900, 900};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    GetWindowRect(settings_window, &before_scaling);
    int room_wide = work.right - work.left, room_high = work.bottom - work.top;
    int wide = before_scaling.right - before_scaling.left, high = before_scaling.bottom - before_scaling.top;
    printf("  the screen has %d x %d free, the window takes %d x %d\n", room_wide, room_high, wide, high);
    CHECK(before_scaling.left >= work.left && before_scaling.top >= work.top && before_scaling.right <= work.right
          && before_scaling.bottom <= work.bottom);

    section("settings: another display scaling rebuilds the window and keeps what was typed");
    set_field(MUTE_ID_TEST_WORD, L"kept");
    set_field(MUTE_ID_COOLDOWN, L"17");
    SendMessageW(part(MUTE_ID_BEEP), BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(part(MUTE_ID_LANGUAGE), CB_SETCURSEL, 2, 0);
    SendMessageW(part(MUTE_ID_TABS), TCM_SETCURFOCUS, 3, 0);
    pump(200);
    /* The message carries a pointer to a rectangle. Windows copies the
       rectangle from this program to the other one, Wine hands the bare
       address over: the rectangle is put at one address that both have. */
    RECT *remote = NULL;
    for (uintptr_t attempt = 0; attempt < 64 && !remote; attempt++) {
        /* Far from where either program keeps anything, in steps of the 64 KB that allocations are aligned to. */
        void *wanted = (void *)((uintptr_t)0x0000004d55000000 + attempt * 0x100000);
        RECT *here = VirtualAlloc(wanted, sizeof(RECT), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (here && VirtualAllocEx(process, here, sizeof(RECT), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE) == here)
            remote = here;
        else if (here)
            VirtualFree(here, 0, MEM_RELEASE);
    }
    CHECK(remote != NULL);
    if (remote) {
        *remote = suggested;
        CHECK(WriteProcessMemory(process, remote, &suggested, sizeof(suggested), NULL));
        SetLastError(0);
        LRESULT answer = SendMessageW(settings_window, WM_DPICHANGED, MAKEWPARAM(144, 144), (LPARAM)remote);
        DWORD problem = GetLastError();
        pump(400);
        GetWindowRect(settings_window, &after_scaling);
        int now_wide = after_scaling.right - after_scaling.left, now_high = after_scaling.bottom - after_scaling.top;
        printf("  at 150 %% the window is at %ld, %ld and takes %d x %d (answer %ld, error %lu)\n",
               (long)after_scaling.left, (long)after_scaling.top, now_wide, now_high, (long)answer, (unsigned long)problem);
        CHECK(after_scaling.left == 30 && after_scaling.top == 30);
        if (wide * 3 / 2 <= room_wide && high * 3 / 2 <= room_high) {
            CHECK(now_wide > wide * 14 / 10 && now_high > high * 13 / 10);
        } else {
            /* Too large for this screen at 150 %: it has to use the room there is, and no more. */
            printf("  this screen is too small for the window at 150 %%: it has to fit instead\n");
            CHECK(now_wide <= room_wide && now_high <= room_high);
            CHECK(now_high > room_high * 9 / 10 || now_wide > room_wide * 9 / 10);
        }
        CHECK(message_is(MUTE_ID_TEST_WORD, L"kept") && message_is(MUTE_ID_COOLDOWN, L"17"));
        CHECK(SendMessageW(part(MUTE_ID_BEEP), BM_GETCHECK, 0, 0) == BST_CHECKED);
        CHECK(SendMessageW(part(MUTE_ID_LANGUAGE), CB_GETCURSEL, 0, 0) == 2);
        CHECK(SendMessageW(part(MUTE_ID_TABS), TCM_GETCURSEL, 0, 0) == 3 && IsWindowVisible(part(MUTE_ID_LANGUAGE)));
        CHECK(message_is(MUTE_ID_SAVE, L"Save") && message_is(MUTE_ID_PAUSE, L"Pause 5 min"));
        controls_fit();
        suggested.left = suggested.top = 20;
        *remote = suggested;
        WriteProcessMemory(process, remote, &suggested, sizeof(suggested), NULL);
        SendMessageW(settings_window, WM_DPICHANGED, MAKEWPARAM(96, 96), (LPARAM)remote);
        pump(400);
        GetWindowRect(settings_window, &after_scaling);
        CHECK(after_scaling.left == 20 && after_scaling.top == 20);
        CHECK(after_scaling.right - after_scaling.left == wide && after_scaling.bottom - after_scaling.top == high);
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        VirtualFree(remote, 0, MEM_RELEASE);
    }
    set_field(MUTE_ID_COOLDOWN, L"3");
    SendMessageW(part(MUTE_ID_BEEP), BM_SETCHECK, BST_UNCHECKED, 0);
    SendMessageW(part(MUTE_ID_LANGUAGE), CB_SETCURSEL, 1, 0);
    SendMessageW(part(MUTE_ID_TABS), TCM_SETCURFOCUS, 0, 0);
    pump(200);

    section("settings: saving, and refusing what is wrong");
    set_field(MUTE_ID_COOLDOWN, L"12");
    SendMessageW(part(MUTE_ID_BEEP), BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(part(MUTE_ID_FILTER_RU), BM_SETCHECK, BST_UNCHECKED, 0);
    set_field(MUTE_ID_ALLOW, L"Scunthorpe\r\nassembly\r\n");
    set_field(MUTE_ID_EXTRA, L"darn*\r\nheck");
    set_field(MUTE_ID_PAUSE_MINUTES, L"7");
    pump(100);
    CHECK(message_is(MUTE_ID_PAUSE, L"Pause 7 min"));
    push(MUTE_ID_SAVE);
    CHECK(message_is(MUTE_ID_MESSAGE, L"Settings saved."));
    mute_settings saved;
    mute_settings_load(&saved);
    CHECK(saved.cooldown_seconds == 12 && saved.beep && !saved.filter_ru && saved.filter_en && saved.pause_minutes == 7);
    CHECK(saved.allow_count == 2 && !strcmp(saved.allow_words[0], "scunthorpe") && saved.extra_count == 2
          && !strcmp(saved.extra_words[0], "darn*"));
    mute_settings_free(&saved);
    set_field(MUTE_ID_COOLDOWN, L"99");
    push(MUTE_ID_SAVE);
    CHECK(message_is(MUTE_ID_MESSAGE,
                     L"Could not save: The pause after a swear word must be a whole number from 3 to 60 seconds."));
    set_field(MUTE_ID_COOLDOWN, L"12");
    set_field(MUTE_ID_ALLOW, L"two words");
    push(MUTE_ID_SAVE);
    CHECK(message_is(MUTE_ID_MESSAGE, L"Could not save: Use one word per line, without spaces inside."));
    mute_settings_load(&saved);
    CHECK(saved.cooldown_seconds == 12 && saved.allow_count == 2);
    mute_settings_free(&saved);
    set_field(MUTE_ID_ALLOW, L"scunthorpe");

    section("settings: the word check");
    set_field(MUTE_ID_TEST_WORD, L"");
    push(MUTE_ID_TEST_BUTTON);
    CHECK(message_is(MUTE_ID_TEST_RESULT, L"Type a word to check."));
    set_field(MUTE_ID_TEST_WORD, L"assume");
    push(MUTE_ID_TEST_BUTTON);
    CHECK(message_is(MUTE_ID_TEST_RESULT, L"Allowed by the current rules."));
    set_field(MUTE_ID_TEST_WORD, L" fuck ");
    push(MUTE_ID_TEST_BUTTON);
    CHECK(message_is(MUTE_ID_TEST_RESULT, L"Blocked immediately \x00B7 English profanity."));
    set_field(MUTE_ID_TEST_WORD, L"ass");
    push(MUTE_ID_TEST_BUTTON);
    CHECK(message_is(MUTE_ID_TEST_RESULT, L"Blocked when the word ends \x00B7 English profanity."));
    set_field(MUTE_ID_TEST_WORD, L"darnit");
    push(MUTE_ID_TEST_BUTTON);
    CHECK(message_is(MUTE_ID_TEST_RESULT, L"Blocked immediately \x00B7 your blocked words."));
    /* The check uses what the window shows, saved or not. */
    SendMessageW(part(MUTE_ID_FILTER_EN), BM_SETCHECK, BST_UNCHECKED, 0);
    set_field(MUTE_ID_TEST_WORD, L"fuck");
    push(MUTE_ID_TEST_BUTTON);
    CHECK(message_is(MUTE_ID_TEST_RESULT, L"Allowed by the current rules."));
    SendMessageW(part(MUTE_ID_FILTER_EN), BM_SETCHECK, BST_CHECKED, 0);

    section("settings: pause and resume");
    push(MUTE_ID_PAUSE);
    CHECK(message_is(MUTE_ID_MESSAGE, L"Paused for 7 min.") && is_paused());
    CHECK(paused_until() > mute_wall_clock() + 6 * 60 && paused_until() < mute_wall_clock() + 8 * 60);
    push(MUTE_ID_RESUME);
    CHECK(message_is(MUTE_ID_MESSAGE, L"Filtering resumed if the background process is running.") && !is_paused());

    section("settings: Start installs the app for this account and starts the guard");
    CHECK(!guard_running() && !installed_copy_exists());
    set_field(MUTE_ID_COOLDOWN, L"3");
    SendMessageW(part(MUTE_ID_ESCALATE), BM_SETCHECK, BST_UNCHECKED, 0);
    SendMessageW(part(MUTE_ID_BEEP), BM_SETCHECK, BST_UNCHECKED, 0);
    SetEnvironmentVariableW(L"MUTE_TEST_JUDGE_INJECTED", L"1");
    PostMessageW(part(MUTE_ID_START), BM_CLICK, 0, 0);
    pump(300);
    CHECK(wait_for(buttons_enabled, true, 10000));
    CHECK(message_is(MUTE_ID_MESSAGE,
                     L"Mute is running in the background and will start when you sign in. You can close Settings."));
    CHECK(guard_ready() && installed_copy_exists() && run_key_set());
    CHECK(message_is(MUTE_ID_STATUS, L"The background filter is running. You can close this settings window."));
    CHECK(SendMessageW(part(MUTE_ID_ENABLED), BM_GETCHECK, 0, 0) == BST_CHECKED);

    section("settings: words typed into Mute's own window are not judged");
    /* The guard that Start launched does not judge sent keys, so use one that does. */
    CHECK(set_event(MUTE_STOP_EVENT) && wait_for(guard_running, false, 5000));
    CHECK(start_guard(true));
    SendMessageW(part(MUTE_ID_TABS), TCM_SETCURFOCUS, 1, 0);
    pump(300);
    CHECK(IsWindowVisible(part(MUTE_ID_TEST_WORD)));
    set_field(MUTE_ID_TEST_WORD, L"");
    ShowWindow(window, SW_HIDE);   /* out of the way of the mouse */
    SetWindowPos(settings_window, NULL, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    CHECK(to_front(settings_window));
    click(part(MUTE_ID_TEST_WORD));
    type(L"fuck ");
    CHECK(message_is(MUTE_ID_TEST_WORD, L"fuck ") && !cooldown_showing());
    /* The same keys in any other window are blocked. */
    ShowWindow(window, SW_SHOW);
    CHECK(to_front(window));
    clear_field(edit);
    type(L"fuck");
    CHECK(shows(edit, L""));
    expect_cooldown();

    section("settings: Stop ends the guard and the start at sign-in");
    PostMessageW(part(MUTE_ID_STOP), BM_CLICK, 0, 0);
    pump(300);
    CHECK(wait_for(buttons_enabled, true, 10000));
    CHECK(message_is(MUTE_ID_MESSAGE, L"Mute is disabled; automatic startup has been removed."));
    CHECK(!guard_running() && !run_key_set() && installed_copy_exists());
    if (guard_process) {
        CHECK(WaitForSingleObject(guard_process, 3000) == WAIT_OBJECT_0);
        CloseHandle(guard_process);
        guard_process = NULL;
    }
    mute_settings_load(&saved);
    CHECK(!saved.enabled);
    mute_settings_free(&saved);

    section("settings: a second copy brings the open window forward and exits");
    CHECK(run(L"settings") == 0);
    close_settings(process);

    section("settings: the Russian interface");
    change_settings(russian_interface);
    process = open_settings();
    CHECK(message_is(MUTE_ID_SAVE, L"\x0421\x043E\x0445\x0440\x0430\x043D\x0438\x0442\x044C"));
    CHECK(message_is(MUTE_ID_PAUSE, L"\x041F\x0430\x0443\x0437\x0430 7 \x043C\x0438\x043D"));
    close_settings(process);
    change_settings(english_interface);

    section("settings: the command line installs, switches on and off, and removes");
    CHECK(run(L"on") == 0 && guard_ready() && run_key_set());
    CHECK(says("Mute is running in the background and will start when you sign in. You can close Settings.\n"));
    CHECK(run(L"status") == 0 && says("Profanity filter: on\n"));
    CHECK(run(L"off") == 0 && !guard_running() && !run_key_set());
    CHECK(says("Mute is disabled; automatic startup has been removed.\n"));
    CHECK(run(L"status") == 0 && says("Profanity filter: off\n"));
    CHECK(run(L"allow Scunthorpe") == 0 && says("Allowed: scunthorpe\n"));
    CHECK(run(L"words") == 0 && strstr(said, "Allowed words: scunthorpe\n"));
    CHECK(run(L"uninstall") == 0 && !installed_copy_exists());
    CHECK(strstr(said, "Your settings and dictionaries have been kept.\n"));
    char *path = mute_config_path();
    CHECK(mute_file_exists(path));   /* the settings are kept */
    free(path);
}

/* Open the settings window with sample content on one tab and leave it there
   for a while, to look at it or to take a picture:
   mute-probe.exe Mute.exe --pose TAB SECONDS [ru] */
static int pose(int tab, int seconds, bool russian)
{
    mute_settings settings;
    mute_settings_defaults(&settings);
    static const char *const ALLOWED[] = {"scunthorpe"}, *const BLOCKED[] = {"darn*", "heck"};
    mute_settings_set_words(&settings.allow_words, &settings.allow_count, ALLOWED, 1);
    mute_settings_set_words(&settings.extra_words, &settings.extra_count, BLOCKED, 2);
    strcpy(settings.ui_language, russian ? "ru" : "en");
    mute_settings_save(&settings);
    mute_settings_free(&settings);
    mute_day today = mute_day_today();
    mute_stats_start(today - 9);
    mute_stats_record(today - 3);
    mute_stats_record(today - 3);
    HANDLE process = start(L"settings");
    if (!process || !wait_for(settings_open, true, 8000))
        return 1;
    SetWindowPos(settings_window, NULL, 20, 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    SendMessageW(part(MUTE_ID_TABS), TCM_SETCURFOCUS, (WPARAM)tab, 0);
    set_field(MUTE_ID_TEST_WORD, L"ass");
    push(MUTE_ID_TEST_BUTTON);
    RECT area;
    GetWindowRect(settings_window, &area);
    printf("window %ld %ld %ld %ld\n", area.left, area.top, area.right, area.bottom);
    fflush(stdout);
    pump((DWORD)seconds * 1000);
    PostMessageW(settings_window, WM_CLOSE, 0, 0);
    WaitForSingleObject(process, 3000);
    CloseHandle(process);
    return 0;
}

int wmain(int count, wchar_t **arguments);

int wmain(int count, wchar_t **arguments)
{
    wchar_t allowed[4];
    if (GetEnvironmentVariableW(L"MUTE_PROBE_SANDBOX", allowed, 4) != 1 || allowed[0] != L'1') {
        puts("This program types and clicks on the desktop and installs Mute for the current account.\n"
             "Run it only in a throwaway session, with MUTE_PROBE_SANDBOX=1.");
        return 2;
    }
    if (count < 2 || !GetFullPathNameW(arguments[1], MAX_PATH, program, NULL)) {
        puts("usage: mute-probe.exe PATH\\TO\\Mute.exe");
        return 2;
    }
    if (guard_running()) {
        puts("A Mute guard is already running in this session; the checks need a session without one.");
        return 2;
    }
    /* Settings, counters and the installed copy go to a fresh temporary folder. */
    wchar_t base[MAX_PATH], folder[MAX_PATH];
    DWORD size = GetTempPathW(MAX_PATH, base);
    if (!size || size >= MAX_PATH)
        return 2;
    _snwprintf(folder, MAX_PATH, L"%lsmute-probe-%lu-%lu", base, (unsigned long)GetCurrentProcessId(),
               (unsigned long)GetTickCount());
    if (!CreateDirectoryW(folder, NULL) || !SetEnvironmentVariableW(L"XDG_CONFIG_HOME", folder))
        return 2;
    if (count >= 5 && !wcscmp(arguments[2], L"--pose"))
        return pose(_wtoi(arguments[3]), _wtoi(arguments[4]), count > 5 && !wcscmp(arguments[5], L"ru"));
    mute_settings settings;
    mute_settings_defaults(&settings);
    quick_cooldown(&settings);
    if (!mute_settings_save(&settings))
        return 2;
    mute_settings_free(&settings);

    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW class = {.lpfnWndProc = procedure, .hInstance = instance, .lpszClassName = L"MuteProbe",
                       .hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1), .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW)};
    RegisterClassW(&class);
    window = CreateWindowExW(0, L"MuteProbe", L"Mute probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 520, 240,
                             NULL, NULL, instance, NULL);
    edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 10, 10, 480, 26, window,
                           (HMENU)(INT_PTR)ID_EDIT, instance, NULL);
    password = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_PASSWORD, 10, 46,
                               480, 26, window, (HMENU)(INT_PTR)ID_PASSWORD, instance, NULL);
    button = CreateWindowExW(0, L"BUTTON", L"Send", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 10, 90, 120, 34, window,
                             (HMENU)(INT_PTR)ID_BUTTON, instance, NULL);
    pump(300);

    section("the desktop accepts keys and mouse presses");
    bool front = to_front(window);
    clear_field(edit);
    type(L"ab");
    int before = clicks;
    click(button);
    if (!front || wcscmp(text_of(edit), L"ab") || clicks != before + 1) {
        printf("This session does not deliver sent keys or mouse presses to a window (foreground: %s, field: %d "
               "characters, clicks: %d). Nothing was checked.\n",
               front ? "yes" : "no", (int)wcslen(text_of(edit)), clicks - before);
        return 77;
    }

    test_guard();
    test_settings();

    if (guard_running())
        set_event(MUTE_STOP_EVENT);
    DestroyWindow(window);
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
