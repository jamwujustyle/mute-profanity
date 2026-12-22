/* The Windows keyboard and mouse guard.

   Unlike an input method, a low-level hook sees keys that are already on
   their way to a program. The guard withholds the key that completes a
   blocked word and removes only the letters it has itself seen go to the same
   window, control and keyboard layout. A mouse press, a shortcut, a
   navigation key, a dead key or an uncertain translation ends that tracking.
   Pasted text and text other programs send are not judged. Password fields of
   the standard Windows controls are skipped; a password field drawn by a
   browser cannot be told apart through these interfaces. A program running
   as administrator may refuse the Backspaces sent from here.

   Two threads. The hook thread owns the hooks and answers every key within
   microseconds: it never touches the disk and never draws. The worker thread
   reads settings and word lists, keeps the counters and owns the cooldown
   screen. The only state they share is the policy and its rules, behind one
   lock that the worker holds for a pointer swap and no longer. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "controller.h"
#include "../core/config.h"
#include "../core/files.h"
#include "../core/stats.h"
#include "../core/unicode.h"

enum {
    WORK_STOP = WM_APP + 1,   /* thread messages for the worker */
    WORK_PAUSE,
    WORK_PENALTY,
    WORK_RELOAD
};

/* The rules in force: settings, word lists and the matcher built from them. */
typedef struct {
    mute_settings settings;
    mute_wordlists *lists;
    mute_matcher *matcher;
} guard_rules;

typedef struct {
    mute_focus focus;
    bool private_field;
} guard_focus;

static struct {
    HINSTANCE instance;
    SRWLOCK lock;               /* guards `controller` and `rules` */
    mute_controller controller;
    guard_rules *rules;
    char *version;              /* what `rules` was built from; worker only */
    DWORD hook_thread, worker_thread;
    HANDLE stop_event, reload_event, ready_event, worker_started;
    HHOOK keyboard, mouse;
    volatile LONG reload_pending, stopping;
    /* Keys as the hook thread saw them. */
    bool down[256], forwarded[256], suppressed[256], caps;
    bool button_forwarded[4], button_suppressed[4];
    bool judge_injected;        /* checks only: treat keys a program sends as typed */
    wchar_t own_path[MAX_PATH];
} guard;

/* ---- rules ---- */

static void rules_free(guard_rules *rules)
{
    if (!rules)
        return;
    mute_matcher_free(rules->matcher);
    mute_wordlists_free(rules->lists);
    mute_settings_free(&rules->settings);
    free(rules);
}

/* Build rules from settings that were just read; the settings are taken over. */
static guard_rules *rules_build(mute_settings *loaded)
{
    guard_rules *rules = mute_alloc(sizeof(*rules));
    rules->settings = *loaded;
    char *directory = mute_wordlist_dir();
    rules->lists = mute_wordlists_new(directory);
    free(directory);
    mute_wordlists_reload(rules->lists);
    rules->matcher = mute_matcher_new(&rules->settings, rules->lists);
    return rules;
}

/* Everything the rules depend on, as text: the settings, then the name, size
   and time of every word-list file. One folder listing, no file is opened. */
static char *rules_version(const mute_settings *settings)
{
    mute_buffer version = {0};
    char *formatted = mute_settings_format(settings);
    mute_buffer_text(&version, formatted);
    free(formatted);
    char *directory = mute_wordlist_dir(), *pattern = mute_path_join(directory, "*.txt");
    wchar_t *wide = mute_wide(pattern);
    WIN32_FIND_DATAW entry;
    HANDLE search = FindFirstFileW(wide, &entry);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            char *name = mute_narrow(entry.cFileName);
            mute_buffer_format(&version, "\n%s %lu %lu %lu %lu", name, (unsigned long)entry.nFileSizeHigh,
                               (unsigned long)entry.nFileSizeLow, (unsigned long)entry.ftLastWriteTime.dwHighDateTime,
                               (unsigned long)entry.ftLastWriteTime.dwLowDateTime);
            free(name);
        } while (FindNextFileW(search, &entry));
        FindClose(search);
    }
    free(wide);
    free(pattern);
    free(directory);
    return version.data ? version.data : mute_strdup("");
}

/* ---- the worker thread: disk, counters and the cooldown screen ---- */

static double cooldown_left(void *context)
{
    (void)context;
    AcquireSRWLockExclusive(&guard.lock);
    double left = mute_controller_active(&guard.controller, mute_wall_clock())
                      ? mute_cooldown_remaining(&guard.controller.cooldown, mute_monotonic()) : 0;
    ReleaseSRWLockExclusive(&guard.lock);
    return left;
}

static void work_reload(bool explicit_refresh)
{
    mute_settings loaded;
    mute_settings_load(&loaded);
    char *version = rules_version(&loaded);
    bool changed = !guard.version || strcmp(version, guard.version);
    guard_rules *retired = NULL;
    if (changed) {
        guard_rules *fresh = rules_build(&loaded);
        AcquireSRWLockExclusive(&guard.lock);
        retired = guard.rules;
        guard.rules = fresh;
        mute_controller_update(&guard.controller, &fresh->settings, fresh->matcher, explicit_refresh, mute_wall_clock());
        ReleaseSRWLockExclusive(&guard.lock);
        free(guard.version);
        guard.version = version;
    } else {
        if (explicit_refresh) {
            AcquireSRWLockExclusive(&guard.lock);
            mute_controller_update(&guard.controller, &guard.rules->settings, guard.rules->matcher, true,
                                   mute_wall_clock());
            ReleaseSRWLockExclusive(&guard.lock);
        }
        mute_settings_free(&loaded);
        free(version);
    }
    rules_free(retired);
    if ((changed || explicit_refresh) && cooldown_left(NULL) <= 0)
        mute_overlay_hide();
}

static void work_pause(void)
{
    /* The pause already holds in memory; here it is written down, so that
       the settings window and a later start know about it too. */
    mute_overlay_hide();
    AcquireSRWLockExclusive(&guard.lock);
    double until = guard.controller.local_pause_until;
    ReleaseSRWLockExclusive(&guard.lock);
    mute_settings current;
    mute_settings_load(&current);
    current.paused_until = until;
    mute_settings_save(&current);
    mute_settings_free(&current);
}

static void work_penalty(void)
{
    AcquireSRWLockExclusive(&guard.lock);
    bool count = guard.rules->settings.track_stats, beep = guard.rules->settings.beep;
    ReleaseSRWLockExclusive(&guard.lock);
    double left = cooldown_left(NULL);
    if (left > 0)
        mute_overlay_show(guard.instance, ceil(left), beep, cooldown_left, NULL);
    else
        mute_overlay_hide();
    if (count)
        mute_stats_record(mute_day_today());   /* counting is optional: a failure changes nothing */
}

static DWORD WINAPI worker(void *unused)
{
    (void)unused;
    MSG message;
    PeekMessageW(&message, NULL, WM_USER, WM_USER, PM_NOREMOVE);   /* gives this thread its message queue */
    SetEvent(guard.worker_started);
    if (guard.rules->settings.track_stats)
        mute_stats_start(mute_day_today());   /* a clean run is measured from the day the guard first ran */
    HANDLE controls[2] = {guard.stop_event, guard.reload_event};
    for (;;) {
        DWORD woken = MsgWaitForMultipleObjects(2, controls, FALSE, INFINITE, QS_ALLINPUT);
        if (woken == WAIT_OBJECT_0) {
            /* Another copy asked the guard to stop: end the hook thread's loop. */
            InterlockedExchange(&guard.stopping, 1);
            PostThreadMessageW(guard.hook_thread, WM_QUIT, 0, 0);
        } else if (woken == WAIT_OBJECT_0 + 1) {
            work_reload(true);
        } else if (woken == WAIT_FAILED) {
            return 1;
        }
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
            if (message.hwnd) {
                DispatchMessageW(&message);
                continue;
            }
            switch (message.message) {
            case WORK_STOP:
                mute_overlay_hide();
                return 0;
            case WORK_PAUSE:
                work_pause();
                break;
            case WORK_PENALTY:
                work_penalty();
                break;
            case WORK_RELOAD:
                work_reload(false);
                InterlockedExchange(&guard.reload_pending, 0);
                break;
            }
        }
    }
}

static void ask_worker(UINT what)
{
    /* One reload at a time is enough, however many words were typed meanwhile. */
    if (what == WORK_RELOAD && InterlockedExchange(&guard.reload_pending, 1))
        return;
    if (!PostThreadMessageW(guard.worker_thread, what, 0, 0) && what == WORK_RELOAD)
        InterlockedExchange(&guard.reload_pending, 0);
}

/* ---- the hook thread ---- */

/* Mute's own settings window is where blocked words are entered and checked:
   what is typed there goes nowhere and is not judged. The window must belong
   to this very program file, not merely carry its class name. */
static bool own_settings_window(HWND window)
{
    wchar_t name[64];
    if (!GetClassNameW(window, name, 64) || wcscmp(name, MUTE_SETTINGS_CLASS))
        return false;
    DWORD process_id = 0;
    GetWindowThreadProcessId(window, &process_id);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process_id);
    if (!process)
        return false;
    wchar_t path[MAX_PATH];
    DWORD size = MAX_PATH;
    bool own = QueryFullProcessImageNameW(process, 0, path, &size)
               && CompareStringOrdinal(path, -1, guard.own_path, -1, TRUE) == CSTR_EQUAL;
    CloseHandle(process);
    return own;
}

static guard_focus read_focus(void)
{
    guard_focus result = {{true, 0, 0, 0}, false};
    HWND foreground = GetForegroundWindow();
    DWORD thread = foreground ? GetWindowThreadProcessId(foreground, NULL) : 0;
    GUITHREADINFO info = {.cbSize = sizeof(info)};
    HWND focused = thread && GetGUIThreadInfo(thread, &info) ? info.hwndFocus : NULL;
    result.focus.window = (uintptr_t)foreground;
    result.focus.control = (uintptr_t)focused;
    result.focus.layout = (uintptr_t)GetKeyboardLayout(thread);
    if (focused) {
        wchar_t name[128];
        if (GetClassNameW(focused, name, 128) && (!lstrcmpiW(name, L"edit") || !_wcsnicmp(name, L"richedit", 8)))
            result.private_field = (GetWindowLongPtrW(focused, GWL_STYLE) & ES_PASSWORD) != 0;
    }
    if (foreground && !result.private_field)
        result.private_field = own_settings_window(foreground);
    return result;
}

static bool same_focus(const mute_focus *left, const mute_focus *right)
{
    return left->window == right->window && left->control == right->control && left->layout == right->layout;
}

static bool held(int first, int second, int third)
{
    return guard.down[first] || guard.down[second] || (third && guard.down[third]);
}

/* What the key types under the given layout, without disturbing the dead-key
   state of the program that will receive it. */
static mute_key_kind translate(const KBDLLHOOKSTRUCT *data, uintptr_t layout, mute_key_event *event)
{
    BYTE state[256] = {0};
    for (int key = 0; key < 256; key++)
        if (guard.down[key])
            state[key] = 0x80;
    if (held(VK_LSHIFT, VK_RSHIFT, 0))
        state[VK_SHIFT] = 0x80;
    if (held(VK_LCONTROL, VK_RCONTROL, 0))
        state[VK_CONTROL] = 0x80;
    if (held(VK_LMENU, VK_RMENU, 0))
        state[VK_MENU] = 0x80;
    state[VK_CAPITAL] = guard.caps ? 1 : 0;
    wchar_t text[MUTE_KEY_TEXT_MAX];
    /* Flag 4 (Windows 10 1607 and later): do not change the keyboard state. */
    int count = ToUnicodeEx(data->vkCode, data->scanCode, state, text, MUTE_KEY_TEXT_MAX, 4, (HKL)layout);
    if (count < 0)
        return MUTE_KEY_DEAD;
    if (count == 0 || count > MUTE_KEY_TEXT_MAX)
        return MUTE_KEY_UNKNOWN;
    for (int index = 0; index < count; index++) {
        mute_char c = text[index];
        if (c >= 0xD800 && c < 0xDC00 && index + 1 < count && text[index + 1] >= 0xDC00 && text[index + 1] < 0xE000)
            c = 0x10000 + ((c - 0xD800) << 10) + (text[++index] - 0xDC00);
        event->text[event->text_length++] = c;
    }
    return MUTE_KEY_TEXT;
}

/* Remove `count` characters before the caret, if the keys still go where the
   word went. A partial insertion is never retried: that could delete other text. */
static void erase(int count, const mute_focus *focus)
{
    if (count <= 0 || count > MUTE_MAX_COMPOSITION)
        return;
    guard_focus current = read_focus();
    if (!same_focus(&current.focus, focus) || current.private_field || held(VK_CONTROL, VK_LCONTROL, VK_RCONTROL)
        || held(VK_MENU, VK_LMENU, VK_RMENU) || held(VK_LWIN, VK_RWIN, 0))
        return;
    static INPUT inputs[MUTE_MAX_COMPOSITION * 2];
    memset(inputs, 0, sizeof(INPUT) * (size_t)count * 2);
    for (int index = 0; index < count * 2; index++) {
        inputs[index].type = INPUT_KEYBOARD;
        inputs[index].ki.wVk = VK_BACK;
        inputs[index].ki.dwFlags = index % 2 ? KEYEVENTF_KEYUP : 0;
        inputs[index].ki.dwExtraInfo = MUTE_INJECTION_TAG;
    }
    SendInput((UINT)count * 2, inputs, sizeof(INPUT));
}

static mute_key_kind key_kind(DWORD key)
{
    switch (key) {
    case VK_SHIFT: case VK_CONTROL: case VK_MENU: case VK_CAPITAL: case VK_LWIN: case VK_RWIN: case VK_NUMLOCK:
    case VK_SCROLL: case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL: case VK_LMENU: case VK_RMENU:
        return MUTE_KEY_MODIFIER;
    case VK_BACK:
        return MUTE_KEY_BACKSPACE;
    case VK_TAB: case VK_RETURN: case VK_SPACE:
        return MUTE_KEY_BOUNDARY;
    case VK_ESCAPE: case VK_PRIOR: case VK_NEXT: case VK_END: case VK_HOME: case VK_LEFT: case VK_UP: case VK_RIGHT:
    case VK_DOWN: case VK_INSERT: case VK_DELETE: case VK_APPS:
        return MUTE_KEY_NAVIGATION;
    }
    return MUTE_KEY_TEXT;
}

static LRESULT CALLBACK keyboard_hook(int code, WPARAM message, LPARAM pointer)
{
    const KBDLLHOOKSTRUCT *data = (const KBDLLHOOKSTRUCT *)pointer;
    if (code < 0 || data->vkCode > 255)
        return CallNextHookEx(NULL, code, message, pointer);
    bool injected = (data->flags & LLKHF_INJECTED) != 0;
    if (injected && data->dwExtraInfo == MUTE_INJECTION_TAG)
        return CallNextHookEx(NULL, code, message, pointer);   /* the guard's own Backspaces */
    DWORD key = data->vkCode;
    bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN, was_down = guard.down[key];
    guard.down[key] = down;
    if (!down) {
        /* A key the program saw go down is always released to it, even if a
           cooldown began while it was held. */
        bool blocked = guard.suppressed[key] && !guard.forwarded[key];
        guard.suppressed[key] = guard.forwarded[key] = false;
        return blocked ? 1 : CallNextHookEx(NULL, code, message, pointer);
    }
    if (key == VK_CAPITAL && !was_down)
        guard.caps = !guard.caps;
    bool control = held(VK_CONTROL, VK_LCONTROL, VK_RCONTROL), shift = held(VK_SHIFT, VK_LSHIFT, VK_RSHIFT),
         alt = held(VK_MENU, VK_LMENU, VK_RMENU), windows = held(VK_LWIN, VK_RWIN, 0);
    guard_focus where = read_focus();
    mute_key_event event = {.key = key_kind(key), .focus = where.focus, .down = true,
                            .shortcut = control || alt || windows, .injected = injected && !guard.judge_injected,
                            .private_field = where.private_field,
                            .can_erase = where.focus.window && where.focus.control,
                            .emergency = key == VK_F12 && control && shift};
    if (event.key == MUTE_KEY_TEXT)
        event.key = translate(data, where.focus.layout, &event);
    AcquireSRWLockExclusive(&guard.lock);
    mute_decision decision = mute_controller_key(&guard.controller, &event, mute_monotonic(), mute_wall_clock());
    ReleaseSRWLockExclusive(&guard.lock);
    if (decision.erase)
        erase(decision.erase, &where.focus);
    if (decision.pause)
        ask_worker(WORK_PAUSE);
    else if (decision.seconds)
        ask_worker(WORK_PENALTY);
    if (decision.reload)
        ask_worker(WORK_RELOAD);
    if (decision.suppress) {
        guard.suppressed[key] = true;
        return 1;
    }
    guard.forwarded[key] = true;
    return CallNextHookEx(NULL, code, message, pointer);
}

static LRESULT CALLBACK mouse_hook(int code, WPARAM message, LPARAM pointer)
{
    const MSLLHOOKSTRUCT *data = (const MSLLHOOKSTRUCT *)pointer;
    if (code < 0 || message == WM_MOUSEMOVE)
        return CallNextHookEx(NULL, code, message, pointer);
    if ((data->flags & LLMHF_INJECTED) && data->dwExtraInfo == MUTE_INJECTION_TAG)
        return CallNextHookEx(NULL, code, message, pointer);
    int button = -1;
    bool down = false;
    switch (message) {
    case WM_LBUTTONDOWN: button = 0; down = true; break;
    case WM_LBUTTONUP: button = 0; break;
    case WM_RBUTTONDOWN: button = 1; down = true; break;
    case WM_RBUTTONUP: button = 1; break;
    case WM_MBUTTONDOWN: button = 2; down = true; break;
    case WM_MBUTTONUP: button = 2; break;
    case WM_XBUTTONDOWN: button = 3; down = true; break;
    case WM_XBUTTONUP: button = 3; break;
    }
    double now = mute_monotonic(), wall = mute_wall_clock();
    if (button < 0) {
        /* The wheel: it ends the tracked word, and is withheld during a cooldown. */
        AcquireSRWLockExclusive(&guard.lock);
        mute_controller_reset(&guard.controller);
        bool blocking = mute_controller_blocking(&guard.controller, now, wall);
        ReleaseSRWLockExclusive(&guard.lock);
        return blocking ? 1 : CallNextHookEx(NULL, code, message, pointer);
    }
    if (!down) {
        AcquireSRWLockExclusive(&guard.lock);
        mute_controller_reset(&guard.controller);
        ReleaseSRWLockExclusive(&guard.lock);
        bool blocked = guard.button_suppressed[button] && !guard.button_forwarded[button];
        guard.button_suppressed[button] = guard.button_forwarded[button] = false;
        return blocked ? 1 : CallNextHookEx(NULL, code, message, pointer);
    }
    /* A press ends the typed word. It is judged before the press can reach a
       Send button; the focus is only read when a word is being tracked. */
    AcquireSRWLockExclusive(&guard.lock);
    bool tracking = guard.controller.text.length > 0;
    ReleaseSRWLockExclusive(&guard.lock);
    guard_focus where = {{0}, false};
    if (tracking)
        where = read_focus();
    bool can_erase = tracking && where.focus.window && where.focus.control && !where.private_field;
    AcquireSRWLockExclusive(&guard.lock);
    mute_decision decision = mute_controller_pointer(&guard.controller, where.focus, can_erase, now, wall);
    ReleaseSRWLockExclusive(&guard.lock);
    if (decision.erase)
        erase(decision.erase, &where.focus);
    if (decision.seconds)
        ask_worker(WORK_PENALTY);
    if (decision.suppress) {
        guard.button_suppressed[button] = true;
        return 1;
    }
    guard.button_forwarded[button] = true;
    return CallNextHookEx(NULL, code, message, pointer);
}

static int failed(mute_buffer *err, const char *what)
{
    mute_buffer_format(err, "Could not start the Windows keyboard guard: %s (error %lu).\n", what,
                       (unsigned long)GetLastError());
    return 1;
}

int mute_guard_run(HINSTANCE instance, mute_buffer *err)
{
    HANDLE mutex = CreateMutexW(NULL, FALSE, MUTE_MUTEX_NAME);
    if (!mutex)
        return failed(err, "the session lock");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);   /* a guard is running already */
        return 0;
    }
    memset(&guard, 0, sizeof(guard));
    guard.instance = instance;
    InitializeSRWLock(&guard.lock);
    /* The control events exist from the first moment the lock does, so that a
       copy that sees the guard running can always ask it to stop. */
    guard.stop_event = CreateEventW(NULL, FALSE, FALSE, MUTE_STOP_EVENT);
    guard.reload_event = CreateEventW(NULL, FALSE, FALSE, MUTE_RELOAD_EVENT);
    guard.ready_event = CreateEventW(NULL, TRUE, FALSE, MUTE_READY_EVENT);
    guard.worker_started = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (guard.ready_event)
        ResetEvent(guard.ready_event);
    GetModuleFileNameW(NULL, guard.own_path, MAX_PATH);
    wchar_t probe[4];
    guard.judge_injected = GetEnvironmentVariableW(L"MUTE_TEST_JUDGE_INJECTED", probe, 4) == 1 && probe[0] == L'1';

    mute_settings loaded;
    mute_settings_load(&loaded);
    guard.version = rules_version(&loaded);
    guard.rules = rules_build(&loaded);
    mute_controller_init(&guard.controller, &guard.rules->settings, guard.rules->matcher);

    /* Left and right modifiers are tracked as the hook reports them; the
       generic codes would stay held for ever after the specific release. */
    static const int HELD_AT_START[] = {VK_LSHIFT, VK_RSHIFT, VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN};
    for (size_t index = 0; index < sizeof(HELD_AT_START) / sizeof(HELD_AT_START[0]); index++)
        guard.down[HELD_AT_START[index]] = (GetAsyncKeyState(HELD_AT_START[index]) & 0x8000) != 0;
    guard.caps = (GetKeyState(VK_CAPITAL) & 1) != 0;

    int status = 0;
    HANDLE thread = NULL;
    MSG message;
    PeekMessageW(&message, NULL, WM_USER, WM_USER, PM_NOREMOVE);   /* the queue exists before anyone can post WM_QUIT */
    guard.hook_thread = GetCurrentThreadId();
    if (!guard.stop_event || !guard.reload_event || !guard.ready_event || !guard.worker_started) {
        status = failed(err, "its control events");
        goto done;
    }
    thread = CreateThread(NULL, 0, worker, NULL, 0, &guard.worker_thread);
    if (!thread || WaitForSingleObject(guard.worker_started, 5000) != WAIT_OBJECT_0) {
        status = failed(err, "its worker thread");
        goto done;
    }
    guard.keyboard = SetWindowsHookExW(WH_KEYBOARD_LL, keyboard_hook, instance, 0);
    if (guard.keyboard)
        guard.mouse = SetWindowsHookExW(WH_MOUSE_LL, mouse_hook, instance, 0);
    if (!guard.keyboard || !guard.mouse) {
        status = failed(err, "the keyboard and mouse hooks");
        goto done;
    }
    if (!guard.stopping && !SetEvent(guard.ready_event)) {
        status = failed(err, "its ready signal");
        goto done;
    }
    for (;;) {
        BOOL more = GetMessageW(&message, NULL, 0, 0);
        if (more == -1)
            status = failed(err, "its message loop");
        if (more <= 0)
            break;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

done:
    if (guard.ready_event)
        ResetEvent(guard.ready_event);
    if (guard.mouse)
        UnhookWindowsHookEx(guard.mouse);
    if (guard.keyboard)
        UnhookWindowsHookEx(guard.keyboard);
    if (thread) {
        PostThreadMessageW(guard.worker_thread, WORK_STOP, 0, 0);
        if (WaitForSingleObject(thread, 2000) != WAIT_OBJECT_0)
            TerminateThread(thread, 1);   /* stuck on a disk that went away: the process is ending anyway */
        CloseHandle(thread);
    }
    HANDLE handles[] = {guard.stop_event, guard.reload_event, guard.ready_event, guard.worker_started, mutex};
    for (size_t index = 0; index < sizeof(handles) / sizeof(handles[0]); index++)
        if (handles[index])
            CloseHandle(handles[index]);
    mute_controller_free(&guard.controller);
    rules_free(guard.rules);
    free(guard.version);
    return status;
}

/* ---- what other copies of the program ask of the running guard ---- */

bool mute_guard_running(void)
{
    HANDLE mutex = OpenMutexW(SYNCHRONIZE, FALSE, MUTE_MUTEX_NAME);
    if (!mutex)
        return false;
    CloseHandle(mutex);
    return true;
}

bool mute_guard_ready(void)
{
    if (!mute_guard_running())
        return false;
    HANDLE event = OpenEventW(SYNCHRONIZE, FALSE, MUTE_READY_EVENT);
    if (!event)
        return false;
    bool ready = WaitForSingleObject(event, 0) == WAIT_OBJECT_0;
    CloseHandle(event);
    return ready;
}

static bool set_event(const wchar_t *name)
{
    HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
    if (!event)
        return false;
    bool sent = SetEvent(event) != 0;
    CloseHandle(event);
    return sent;
}

bool mute_guard_stop(void) { return set_event(MUTE_STOP_EVENT); }
bool mute_guard_refresh(void) { return set_event(MUTE_RELOAD_EVENT); }
