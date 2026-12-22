/* The parts of the Windows program: one executable, Mute.exe, that is the
   background guard, the settings window and the terminal command. */
#ifndef MUTE_WINDOWS_APP_H
#define MUTE_WINDOWS_APP_H

#include <stdbool.h>
#include <windows.h>

#include "../core/json.h"

/* One guard per sign-in session, found by other copies through these names. */
#define MUTE_MUTEX_NAME L"Local\\MuteProfanity.Background"
#define MUTE_STOP_EVENT L"Local\\MuteProfanity.Stop"
#define MUTE_RELOAD_EVENT L"Local\\MuteProfanity.Reload"
#define MUTE_READY_EVENT L"Local\\MuteProfanity.Ready"
/* Marks the Backspaces the guard sends itself, so that it lets them through. */
#define MUTE_INJECTION_TAG 0x4D555445u

#define MUTE_SETTINGS_CLASS L"MuteSettingsWindow"
#define MUTE_COOLDOWN_CLASS L"MuteCooldownScreen"
#define MUTE_PROGRAM "Mute.exe"

/* The controls of the settings window. The checks find them by these numbers. */
enum {
    MUTE_ID_TABS = 100, MUTE_ID_STATUS, MUTE_ID_START, MUTE_ID_STOP, MUTE_ID_MESSAGE, MUTE_ID_PAUSE, MUTE_ID_RESUME,
    MUTE_ID_SAVE,
    MUTE_ID_ENABLED = 200, MUTE_ID_INSTANT, MUTE_ID_ERASE, MUTE_ID_ESCALATE, MUTE_ID_BEEP, MUTE_ID_FILTER_RU,
    MUTE_ID_FILTER_EN, MUTE_ID_ABBREVIATIONS, MUTE_ID_TRACK_STATS,
    MUTE_ID_COOLDOWN = 300, MUTE_ID_PAUSE_MINUTES, MUTE_ID_ALLOW, MUTE_ID_EXTRA, MUTE_ID_LANGUAGE,
    MUTE_ID_TEST_WORD = 400, MUTE_ID_TEST_BUTTON, MUTE_ID_TEST_RESULT, MUTE_ID_STATS_SUMMARY, MUTE_ID_STATS_RESET,
    MUTE_ID_OPEN_DICTIONARIES
};

/* ---- guard.c: the keyboard and mouse guard ---- */

/* Run the guard until it is asked to stop. Returns the exit status. */
int mute_guard_run(HINSTANCE instance, mute_buffer *err);
bool mute_guard_running(void);
/* True once the running guard has installed both of its hooks. */
bool mute_guard_ready(void);
/* Ask the running guard to unhook and exit; nothing is killed. */
bool mute_guard_stop(void);
/* Ask it to read the settings again now, not at the next typed word. */
bool mute_guard_refresh(void);

/* ---- overlay.c: the cooldown screen ---- */

/* Seconds left; the screen closes itself when this reaches zero. */
typedef double (*mute_overlay_clock)(void *context);

/* Cover every monitor for `seconds`. The windows belong to the calling
   thread, which must keep handling messages. They never take the focus. */
bool mute_overlay_show(HINSTANCE instance, double seconds, bool beep, mute_overlay_clock clock, void *context);
void mute_overlay_hide(void);
bool mute_overlay_visible(void);
/* Show it for `seconds` and return when it has closed: Mute.exe --intervention N. */
int mute_overlay_preview(HINSTANCE instance, double seconds);

/* ---- setup.c: the app for this user ---- */

int mute_setup_install(mute_buffer *out, mute_buffer *err);
int mute_setup_enable(mute_buffer *out, mute_buffer *err);
int mute_setup_disable(mute_buffer *out, mute_buffer *err);
int mute_setup_uninstall(mute_buffer *out, mute_buffer *err);
int mute_setup_doctor(mute_buffer *out);
/* The folder the app copies itself into; allocated. */
char *mute_setup_application_dir(void);

/* ---- settings.c: the settings window ---- */

int mute_settings_window(HINSTANCE instance);

/* ---- shared helpers (main.c) ---- */

/* The DPI a window is shown at; 96 is 100 %. */
int mute_window_dpi(HWND window);
/* The path of this executable; allocated UTF-16. */
wchar_t *mute_self_path(void);

#endif
