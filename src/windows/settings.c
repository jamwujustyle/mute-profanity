/* The settings window: ordinary Windows controls, laid out here in code so
   that English and Russian texts of any length fit, at any display scaling.

   The window only edits the settings file and starts or stops the background
   guard; closing it stops nothing. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"

#include <commctrl.h>
#include <shellapi.h>

#include "../core/commands.h"
#include "../core/config.h"
#include "../core/files.h"
#include "../core/matcher.h"
#include "../core/stats.h"
#include "../core/texts.h"
#include "../core/unicode.h"
#include "../core/wordlists.h"
#include "../core/words.h"

enum { PAGES = 4, STATUS_TIMER = 1, STATUS_MS = 3000, SWITCHED = WM_APP + 1 };

static const int FLAGS[] = {MUTE_ID_ENABLED, MUTE_ID_INSTANT, MUTE_ID_ERASE, MUTE_ID_ESCALATE, MUTE_ID_BEEP,
                            MUTE_ID_FILTER_RU, MUTE_ID_FILTER_EN, MUTE_ID_ABBREVIATIONS, MUTE_ID_TRACK_STATS};
static const int FIELDS[] = {MUTE_ID_COOLDOWN, MUTE_ID_PAUSE_MINUTES, MUTE_ID_ALLOW, MUTE_ID_EXTRA, MUTE_ID_TEST_WORD,
                             MUTE_ID_TEST_RESULT, MUTE_ID_MESSAGE};
static const char *const LANGUAGES[] = {"auto", "en", "ru"};

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

static struct {
    HINSTANCE instance;
    HWND window, tabs, pages[PAGES];
    HFONT font, bold, heading;
    int dpi;
    SIZE needs;       /* the inside of the window that the controls ask for */
    mute_language language;
    bool busy;        /* a start or stop is under way */
    bool rebuilding;  /* the controls are being replaced: no commands meanwhile */
} ui;

#define PX(value) MulDiv(value, ui.dpi, 96)
#define T(key) mute_tr(ui.language, MUTE_T_##key)

/* ---- small helpers ---- */

static HWND item(int id)
{
    HWND found = GetDlgItem(ui.window, id);
    for (int page = 0; !found && page < PAGES; page++)
        found = ui.pages[page] ? GetDlgItem(ui.pages[page], id) : NULL;
    return found;
}

static void set_text(int id, const char *text)
{
    wchar_t *wide = mute_wide(text);
    SetWindowTextW(item(id), wide);
    free(wide);
}

/* Show a text that was allocated for this, and free it. */
static void set_text_owned(int id, char *text)
{
    set_text(id, text);
    free(text);
}

static char *get_text(int id)
{
    HWND control = item(id);
    int length = GetWindowTextLengthW(control);
    wchar_t *wide = mute_alloc(((size_t)length + 1) * sizeof(wchar_t));
    GetWindowTextW(control, wide, length + 1);
    char *text = mute_narrow(wide);
    free(wide);
    return text;
}

static bool checked(int id) { return SendMessageW(item(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
static void check(int id, bool on) { SendMessageW(item(id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }

static int text_height(HFONT font, const wchar_t *text, int width)
{
    HDC dc = GetDC(ui.window);
    HGDIOBJ previous = SelectObject(dc, font);
    RECT area = {0, 0, width, 0};
    DrawTextW(dc, *text ? text : L"X", -1, &area, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
    SelectObject(dc, previous);
    ReleaseDC(ui.window, dc);
    return area.bottom;
}

static int text_width(HFONT font, const wchar_t *text)
{
    HDC dc = GetDC(ui.window);
    HGDIOBJ previous = SelectObject(dc, font);
    SIZE size = {0, 0};
    GetTextExtentPoint32W(dc, text, (int)wcslen(text), &size);
    SelectObject(dc, previous);
    ReleaseDC(ui.window, dc);
    return size.cx;
}

/* ---- layout: controls placed one under another ---- */

typedef struct {
    HWND parent;
    int left, width, y;
} flow;

static HWND control(HWND parent, const wchar_t *class, const wchar_t *text, DWORD style, DWORD extended, int id, HFONT font,
                    int x, int y, int width, int height)
{
    HWND created = CreateWindowExW(extended, class, text, WS_CHILD | WS_VISIBLE | style, x, y, width, height, parent,
                                   (HMENU)(INT_PTR)id, ui.instance, NULL);
    SendMessageW(created, WM_SETFONT, (WPARAM)font, FALSE);
    return created;
}

/* A text, wrapped to the width. `lines` reserves room for a text that changes later. */
static HWND label(flow *at, int id, const char *text, HFONT font, int indent, int gap, int lines)
{
    wchar_t *wide = mute_wide(text);
    int width = at->width - indent;
    int height = lines ? text_height(font, L"X", width) * lines : text_height(font, wide, width);
    HWND created = control(at->parent, L"STATIC", wide, SS_LEFT | SS_NOPREFIX, 0, id, font, at->left + indent, at->y, width,
                           height);
    free(wide);
    at->y += height + gap;
    return created;
}

static void checkbox(flow *at, int id, const char *text, const char *hint)
{
    wchar_t *wide = mute_wide(text);
    int height = text_height(ui.font, L"X", at->width) + PX(6);
    control(at->parent, L"BUTTON", wide, BS_AUTOCHECKBOX | WS_TABSTOP, 0, id, ui.font, at->left, at->y, at->width, height);
    free(wide);
    at->y += height + PX(hint ? 0 : 4);
    if (hint)
        label(at, -1, hint, ui.font, PX(18), PX(8), 0);
}

/* A title with a small number field at the right edge. */
static void number(flow *at, int id, const char *title, int low, int high, int gap)
{
    wchar_t *wide = mute_wide(title);
    int height = PX(24), field = PX(64);
    control(at->parent, L"STATIC", wide, SS_LEFT | SS_NOPREFIX | SS_CENTERIMAGE, 0, -1, ui.font, at->left, at->y,
            at->width - field - PX(8), height);
    free(wide);
    HWND edit = control(at->parent, L"EDIT", L"", ES_NUMBER | ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, id, ui.font,
                        at->left + at->width - field, at->y, field, height);
    SendMessageW(edit, EM_SETLIMITTEXT, 4, 0);
    HWND spin = control(at->parent, UPDOWN_CLASSW, L"", UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_NOTHOUSANDS | UDS_SETBUDDYINT, 0,
                        -1, ui.font, 0, 0, 0, 0);
    SendMessageW(spin, UDM_SETBUDDY, (WPARAM)edit, 0);
    SendMessageW(spin, UDM_SETRANGE32, (WPARAM)low, (LPARAM)high);
    at->y += height + gap;
}

static HWND button(HWND parent, int id, const char *text, int x, int y)
{
    wchar_t *wide = mute_wide(text);
    HWND created = control(parent, L"BUTTON", wide, BS_PUSHBUTTON | WS_TABSTOP, 0, id, ui.font, x, y,
                           text_width(ui.font, wide) + PX(28), PX(28));
    free(wide);
    return created;
}

static int width_of(HWND window)
{
    RECT area;
    GetWindowRect(window, &area);
    return area.right - area.left;
}

/* A box for one word per line. */
static void editor(flow *at, int id, int rows)
{
    int height = text_height(ui.font, L"X", at->width) * rows + PX(8);
    HWND edit = control(at->parent, L"EDIT", L"",
                        ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, id,
                        ui.font, at->left, at->y, at->width, height);
    SendMessageW(edit, EM_SETLIMITTEXT, 200000, 0);
    at->y += height + PX(12);
}

/* ---- what the fields hold ---- */

static void set_lines(int id, char **words, size_t count)
{
    mute_buffer joined = {0};
    for (size_t index = 0; index < count; index++) {
        if (index)
            mute_buffer_text(&joined, "\r\n");
        mute_buffer_text(&joined, words[index]);
    }
    set_text(id, joined.data ? joined.data : "");
    mute_buffer_free(&joined);
}

static void set_number(int id, int value)
{
    char text[16];
    snprintf(text, sizeof(text), "%d", value);
    set_text(id, text);
}

static void update_pause_button(void)
{
    char *typed = get_text(MUTE_ID_PAUSE_MINUTES);
    char *end = NULL;
    long minutes = strtol(typed, &end, 10);
    if (*typed && !*end && minutes >= MUTE_PAUSE_MIN && minutes <= MUTE_PAUSE_MAX)
        set_text_owned(MUTE_ID_PAUSE, mute_tr_format(ui.language, MUTE_T_PAUSE_BUTTON, "minutes", typed, NULL));
    free(typed);
}

static void show_settings(const mute_settings *settings)
{
    const bool values[] = {settings->enabled, settings->instant_trigger, settings->erase_blocked, settings->escalate,
                           settings->beep, settings->filter_ru, settings->filter_en, settings->filter_abbreviations,
                           settings->track_stats};
    for (size_t index = 0; index < COUNT(FLAGS); index++)
        check(FLAGS[index], values[index]);
    set_number(MUTE_ID_COOLDOWN, settings->cooldown_seconds);
    set_number(MUTE_ID_PAUSE_MINUTES, settings->pause_minutes);
    set_lines(MUTE_ID_ALLOW, settings->allow_words, settings->allow_count);
    set_lines(MUTE_ID_EXTRA, settings->extra_words, settings->extra_count);
    for (size_t index = 0; index < COUNT(LANGUAGES); index++)
        if (!strcmp(settings->ui_language, LANGUAGES[index]))
            SendMessageW(item(MUTE_ID_LANGUAGE), CB_SETCURSEL, index, 0);
    update_pause_button();
}

/* A whole number from a field, or false with the explanation in `problem`. */
static bool whole(int id, int low, int high, mute_text_key invalid, int *value, const char **problem)
{
    char *typed = get_text(id), *end = NULL;
    long number_typed = strtol(typed, &end, 10);
    bool valid = *typed && !*end && number_typed >= low && number_typed <= high;
    free(typed);
    if (valid)
        *value = (int)number_typed;
    else
        *problem = mute_tr(ui.language, invalid);
    return valid;
}

/* The words of one editor into the settings, or false with the reason. */
static bool read_words(int id, bool blocked, char ***list, size_t *count, const char **problem)
{
    char *typed = get_text(id);
    size_t lines = 1;
    for (const char *c = typed; *c; c++)
        lines += *c == '\n';
    const char **entries = mute_alloc(lines * sizeof(char *));
    size_t found = 0;
    for (char *line = typed; line;) {
        char *end = strchr(line, '\n');
        if (end)
            *end = '\0';
        size_t length = strlen(line);
        if (length && line[length - 1] == '\r')
            line[length - 1] = '\0';
        entries[found++] = line;
        line = end ? end + 1 : NULL;
    }
    char **words = NULL;
    size_t word_count = 0;
    mute_word_issue issue = mute_words_clean(entries, found, blocked, &words, &word_count);
    if (issue == MUTE_WORD_OK) {
        mute_settings_set_words(list, count, (const char *const *)words, word_count);
        mute_words_free(words, word_count);
    } else {
        *problem = mute_tr(ui.language, mute_tr_word_issue(issue));
    }
    free(entries);
    free(typed);
    return issue == MUTE_WORD_OK;
}

/* The settings as the window shows them, on top of what is saved: a pause
   started elsewhere is kept. False with the reason when a field is wrong. */
static bool read_settings(mute_settings *settings, const char **problem)
{
    mute_settings_load(settings);
    bool *const targets[] = {&settings->enabled, &settings->instant_trigger, &settings->erase_blocked, &settings->escalate,
                             &settings->beep, &settings->filter_ru, &settings->filter_en, &settings->filter_abbreviations,
                             &settings->track_stats};
    for (size_t index = 0; index < COUNT(FLAGS); index++)
        *targets[index] = checked(FLAGS[index]);
    LRESULT choice = SendMessageW(item(MUTE_ID_LANGUAGE), CB_GETCURSEL, 0, 0);
    if (choice >= 0 && (size_t)choice < COUNT(LANGUAGES))
        snprintf(settings->ui_language, sizeof(settings->ui_language), "%s", LANGUAGES[choice]);
    if (whole(MUTE_ID_COOLDOWN, MUTE_COOLDOWN_MIN, MUTE_COOLDOWN_MAX, MUTE_T_WIN_COOLDOWN_INVALID,
              &settings->cooldown_seconds, problem)
        && whole(MUTE_ID_PAUSE_MINUTES, MUTE_PAUSE_MIN, MUTE_PAUSE_MAX, MUTE_T_WIN_PAUSE_INVALID, &settings->pause_minutes,
                 problem)
        && read_words(MUTE_ID_ALLOW, false, &settings->allow_words, &settings->allow_count, problem)
        && read_words(MUTE_ID_EXTRA, true, &settings->extra_words, &settings->extra_count, problem))
        return true;
    mute_settings_free(settings);
    return false;
}

/* Save what the window shows. `pause` is NULL, or the moment a pause ends (0 ends one). */
static bool save(const double *pause)
{
    mute_settings settings;
    const char *problem = NULL;
    bool saved = read_settings(&settings, &problem);
    if (saved) {
        if (pause)
            settings.paused_until = *pause;
        saved = mute_settings_save(&settings);
        mute_settings_free(&settings);
        if (!saved)
            problem = "";
    }
    if (saved) {
        mute_guard_refresh();   /* a running guard reads the change now */
        set_text(MUTE_ID_MESSAGE, T(SAVED));
    } else {
        set_text_owned(MUTE_ID_MESSAGE, mute_tr_format(ui.language, MUTE_T_SAVE_FAILED, "error", problem, NULL));
    }
    return saved;
}

/* ---- status, counters, word check ---- */

static void refresh_stats(void)
{
    mute_stats_summary summary;
    mute_stats_summary_for(mute_day_today(), &summary);
    if (!summary.since[0]) {
        set_text(MUTE_ID_STATS_SUMMARY, T(STATS_NONE));
    } else {
        char today[24], week[24], total[24], clean[24], best[24];
        snprintf(today, sizeof(today), "%ld", summary.today);
        snprintf(week, sizeof(week), "%ld", summary.week);
        snprintf(total, sizeof(total), "%ld", summary.total);
        snprintf(clean, sizeof(clean), "%ld", summary.clean_days);
        snprintf(best, sizeof(best), "%ld", summary.best_clean_days);
        char *counts = mute_tr_format(ui.language, MUTE_T_STATS_COUNTS, "today", today, "week", week, "total", total, NULL);
        char *runs = mute_tr_format(ui.language, MUTE_T_STATS_CLEAN, "clean", clean, "best", best, NULL);
        mute_buffer both = {0};
        mute_buffer_format(&both, "%s\r\n%s", counts, runs);
        set_text(MUTE_ID_STATS_SUMMARY, both.data);
        mute_buffer_free(&both);
        free(counts);
        free(runs);
    }
    EnableWindow(item(MUTE_ID_STATS_RESET), summary.since[0] != '\0');
}

static void refresh_status(void)
{
    mute_settings settings;
    mute_settings_load(&settings);
    if (!mute_guard_ready()) {
        set_text(MUTE_ID_STATUS, T(WIN_NOT_RUNNING));
    } else if (!settings.enabled) {
        set_text(MUTE_ID_STATUS, T(WIN_DISABLED));
    } else if (settings.paused_until > mute_wall_clock()) {
        char until[6];
        mute_clock_text(settings.paused_until, until);
        set_text_owned(MUTE_ID_STATUS, mute_tr_format(ui.language, MUTE_T_WIN_PAUSED, "time", until, NULL));
    } else {
        set_text(MUTE_ID_STATUS, T(WIN_RUNNING));
    }
    mute_settings_free(&settings);
    refresh_stats();
}

/* Say what the rules shown here would do with the word. Nothing is saved. */
static void test_word(void)
{
    char *typed = get_text(MUTE_ID_TEST_WORD);
    mute_text text = {0};
    mute_utf8_decode(typed, strlen(typed), &text);
    size_t first = 0, length = text.length;
    while (first < length && mute_isspace(text.data[first]))
        first++;
    while (length > first && mute_isspace(text.data[length - 1]))
        length--;
    if (first == length) {
        set_text(MUTE_ID_TEST_RESULT, T(TESTER_EMPTY));
    } else {
        mute_settings settings;
        const char *problem = NULL;
        if (!read_settings(&settings, &problem)) {
            set_text_owned(MUTE_ID_TEST_RESULT, mute_tr_format(ui.language, MUTE_T_TESTER_FAILED, "error", problem, NULL));
        } else {
            char *directory = mute_wordlist_dir();
            mute_wordlists *lists = mute_wordlists_new(directory);
            mute_wordlists_reload(lists);
            mute_matcher *matcher = mute_matcher_new(&settings, lists);
            mute_verdict verdict = mute_judge(matcher, &settings, text.data + first, length - first);
            if (!verdict.match) {
                set_text(MUTE_ID_TEST_RESULT, T(TESTER_ALLOWED));
            } else {
                char *rule = mute_tr_rule(ui.language, verdict.match);
                set_text_owned(MUTE_ID_TEST_RESULT,
                               mute_tr_format(ui.language, verdict.immediate ? MUTE_T_TESTER_BLOCKED_NOW
                                                                             : MUTE_T_TESTER_BLOCKED_END,
                                              "rule", rule, NULL));
                free(rule);
            }
            mute_matcher_free(matcher);
            mute_wordlists_free(lists);
            free(directory);
            mute_settings_free(&settings);
        }
    }
    mute_text_free(&text);
    free(typed);
}

/* ---- starting and stopping the guard, off the window's thread ---- */

static DWORD WINAPI switch_guard(void *enable)
{
    mute_buffer out = {0}, err = {0};
    int status = enable ? mute_setup_enable(&out, &err) : mute_setup_disable(&out, &err);
    const mute_buffer *said = !status ? &out : err.length ? &err : &out;
    char *text = said->length ? mute_strdup(said->data) : NULL;
    mute_buffer_free(&out);
    mute_buffer_free(&err);
    if (!PostMessageW(ui.window, SWITCHED, (WPARAM)status, (LPARAM)text))
        free(text);
    return 0;
}

static void start_switch(bool enable)
{
    if (ui.busy)
        return;
    check(MUTE_ID_ENABLED, enable);
    double resumed = 0;
    if (!save(enable ? &resumed : NULL))
        return;
    HANDLE thread = CreateThread(NULL, 0, switch_guard, enable ? (void *)1 : NULL, 0, NULL);
    if (!thread) {
        set_text(MUTE_ID_MESSAGE, T(WIN_UPDATE_FAILED));
        return;
    }
    CloseHandle(thread);
    ui.busy = true;
    EnableWindow(item(MUTE_ID_START), FALSE);
    EnableWindow(item(MUTE_ID_STOP), FALSE);
    set_text(MUTE_ID_MESSAGE, T(WIN_UPDATING));
}

static void switched(int status, char *text)
{
    ui.busy = false;
    EnableWindow(item(MUTE_ID_START), TRUE);
    EnableWindow(item(MUTE_ID_STOP), TRUE);
    if (text) {
        size_t length = strlen(text);
        while (length && (text[length - 1] == '\n' || text[length - 1] == '\r'))
            text[--length] = '\0';
    }
    set_text(MUTE_ID_MESSAGE, text && *text ? text : status ? T(WIN_UPDATE_FAILED) : "");
    free(text);
    refresh_status();
}

/* ---- building the window ---- */

static HFONT make_font(int points, int weight)
{
    return CreateFontW(-MulDiv(points, ui.dpi, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

static int page_behavior(flow *at)
{
    checkbox(at, MUTE_ID_ENABLED, T(ENABLED), NULL);
    checkbox(at, MUTE_ID_INSTANT, T(INSTANT), T(INSTANT_HINT));
    checkbox(at, MUTE_ID_ERASE, T(ERASE), T(ERASE_HINT));
    checkbox(at, MUTE_ID_ESCALATE, T(ESCALATE), T(ESCALATE_HINT));
    checkbox(at, MUTE_ID_BEEP, T(BEEP), NULL);
    at->y += PX(6);
    number(at, MUTE_ID_COOLDOWN, T(COOLDOWN), MUTE_COOLDOWN_MIN, MUTE_COOLDOWN_MAX, 0);
    return at->y;
}

static int page_filter(flow *at)
{
    checkbox(at, MUTE_ID_FILTER_RU, T(FILTER_RU), NULL);
    checkbox(at, MUTE_ID_FILTER_EN, T(FILTER_EN), NULL);
    mute_buffer title = {0};
    const char *examples = T(ABBREVIATIONS_HINT);
    size_t length = strlen(examples);
    mute_buffer_format(&title, "%s (%.*s)", T(ABBREVIATIONS), (int)(length && examples[length - 1] == '.' ? length - 1 : length),
                       examples);
    checkbox(at, MUTE_ID_ABBREVIATIONS, title.data, NULL);
    mute_buffer_free(&title);
    at->y += PX(8);
    label(at, -1, T(ALLOW_TITLE), ui.bold, 0, PX(2), 0);
    label(at, -1, T(ALLOW_HINT), ui.font, 0, PX(4), 0);
    editor(at, MUTE_ID_ALLOW, 3);
    label(at, -1, T(EXTRA_TITLE), ui.bold, 0, PX(2), 0);
    label(at, -1, T(EXTRA_HINT), ui.font, 0, PX(4), 0);
    editor(at, MUTE_ID_EXTRA, 3);
    label(at, -1, T(TESTER_TITLE), ui.bold, 0, PX(4), 0);
    HWND test = button(at->parent, MUTE_ID_TEST_BUTTON, T(TESTER_BUTTON), 0, at->y);
    int wide = width_of(test);
    SetWindowPos(test, NULL, at->left + at->width - wide, at->y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    HWND word = control(at->parent, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, MUTE_ID_TEST_WORD, ui.font,
                        at->left, at->y + PX(2), at->width - wide - PX(8), PX(24));
    SendMessageW(word, EM_SETLIMITTEXT, 256, 0);
    wchar_t *placeholder = mute_wide(T(TESTER_PLACEHOLDER));
    SendMessageW(word, EM_SETCUEBANNER, FALSE, (LPARAM)placeholder);
    free(placeholder);
    /* The button was created first so that it could be measured; the word comes first for the Tab key. */
    SetWindowPos(word, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    at->y += PX(28) + PX(6);
    label(at, MUTE_ID_TEST_RESULT, T(TESTER_NOTE), ui.font, 0, 0, 2);
    return at->y;
}

static int page_progress(flow *at)
{
    checkbox(at, MUTE_ID_TRACK_STATS, T(TRACK_STATS), T(TRACK_STATS_HINT));
    at->y += PX(4);
    label(at, MUTE_ID_STATS_SUMMARY, "", ui.font, 0, PX(10), 3);
    button(at->parent, MUTE_ID_STATS_RESET, T(STATS_RESET), at->left, at->y);
    at->y += PX(28) + PX(18);
    label(at, -1, T(WIN_PRIVACY), ui.font, 0, 0, 0);
    return at->y;
}

static int page_other(flow *at)
{
    number(at, MUTE_ID_PAUSE_MINUTES, T(PAUSE_MINUTES), MUTE_PAUSE_MIN, MUTE_PAUSE_MAX, PX(2));
    label(at, -1, T(PAUSE_MINUTES_HINT), ui.font, 0, PX(14), 0);
    int height = PX(24), field = PX(140);
    wchar_t *title = mute_wide(T(UI_LANGUAGE));
    control(at->parent, L"STATIC", title, SS_LEFT | SS_NOPREFIX | SS_CENTERIMAGE, 0, -1, ui.font, at->left, at->y,
            at->width - field - PX(8), height);
    free(title);
    HWND choice = control(at->parent, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, MUTE_ID_LANGUAGE, ui.font,
                          at->left + at->width - field, at->y, field, PX(200));
    static const mute_text_key NAMES[] = {MUTE_T_LANGUAGE_AUTO, MUTE_T_LANGUAGE_EN, MUTE_T_LANGUAGE_RU};
    for (size_t index = 0; index < COUNT(NAMES); index++) {
        wchar_t *name = mute_wide(mute_tr(ui.language, NAMES[index]));
        SendMessageW(choice, CB_ADDSTRING, 0, (LPARAM)name);
        free(name);
    }
    at->y += height + PX(4);
    label(at, -1, T(UI_LANGUAGE_HINT), ui.font, 0, PX(18), 0);
    label(at, -1, T(DICTIONARIES_TITLE), ui.bold, 0, PX(2), 0);
    mute_buffer text = {0};
    mute_buffer_format(&text, "%s %s", T(DICTIONARIES_TEXT), T(WIN_DICTIONARIES_NOTE));
    label(at, -1, text.data, ui.font, 0, PX(8), 0);
    mute_buffer_free(&text);
    button(at->parent, MUTE_ID_OPEN_DICTIONARIES, T(OPEN_DICTIONARIES), at->left, at->y);
    at->y += PX(28);
    return at->y;
}

static BOOL CALLBACK destroy_child(HWND child, LPARAM unused)
{
    (void)unused;
    if (GetParent(child) == ui.window)
        DestroyWindow(child);
    return TRUE;
}

/* Create every control for a scaling and size the window around them. */
static void build(int dpi)
{
    ui.dpi = dpi;
    HFONT old[] = {ui.font, ui.bold, ui.heading};
    ui.font = make_font(9, FW_NORMAL);
    ui.bold = make_font(9, FW_SEMIBOLD);
    ui.heading = make_font(16, FW_SEMIBOLD);
    int margin = PX(16), content = PX(540);
    flow top = {ui.window, margin, content, margin};
    label(&top, -1, T(WIN_HEADING), ui.heading, 0, PX(4), 0);
    label(&top, -1, T(WIN_INTRO), ui.font, 0, PX(10), 0);
    label(&top, MUTE_ID_STATUS, "", ui.bold, 0, PX(8), 2);
    HWND start = button(ui.window, MUTE_ID_START, T(WIN_START), margin, top.y);
    button(ui.window, MUTE_ID_STOP, T(WIN_STOP), margin + width_of(start) + PX(8), top.y);
    top.y += PX(28) + PX(14);

    ui.tabs = control(ui.window, WC_TABCONTROLW, L"", WS_CLIPSIBLINGS | WS_TABSTOP, 0, MUTE_ID_TABS, ui.font, margin, top.y,
                      content, PX(100));
    static const mute_text_key TITLES[PAGES] = {MUTE_T_WIN_BEHAVIOR, MUTE_T_WIN_FILTER, MUTE_T_STATS_TITLE, MUTE_T_WIN_OTHER};
    for (int page = 0; page < PAGES; page++) {
        wchar_t *title = mute_wide(mute_tr(ui.language, TITLES[page]));
        TCITEMW entry = {.mask = TCIF_TEXT, .pszText = title};
        SendMessageW(ui.tabs, TCM_INSERTITEMW, (WPARAM)page, (LPARAM)&entry);
        free(title);
    }
    RECT inner = {0, 0, content, PX(100)};
    SendMessageW(ui.tabs, TCM_ADJUSTRECT, FALSE, (LPARAM)&inner);
    int page_width = inner.right - inner.left, below = PX(100) - inner.bottom, tallest = 0;
    static int (*const FILL[PAGES])(flow *) = {page_behavior, page_filter, page_progress, page_other};
    for (int page = 0; page < PAGES; page++) {
        ui.pages[page] = CreateWindowExW(WS_EX_CONTROLPARENT, L"MuteSettingsPage", L"", WS_CHILD | WS_CLIPCHILDREN,
                                         margin + inner.left, top.y + inner.top, page_width, PX(100), ui.window, NULL,
                                         ui.instance, NULL);
        flow at = {ui.pages[page], PX(14), page_width - PX(28), PX(12)};
        int height = FILL[page](&at) + PX(14);
        tallest = height > tallest ? height : tallest;
    }
    for (int page = 0; page < PAGES; page++)
        SetWindowPos(ui.pages[page], HWND_TOP, 0, 0, page_width, tallest, SWP_NOMOVE);
    SetWindowPos(ui.tabs, NULL, 0, 0, content, inner.top + tallest + below, SWP_NOMOVE | SWP_NOZORDER);
    top.y += inner.top + tallest + below + PX(10);

    label(&top, MUTE_ID_MESSAGE, "", ui.font, 0, PX(8), 2);
    HWND pause = button(ui.window, MUTE_ID_PAUSE, "Pause 120 min    ", margin, top.y);
    button(ui.window, MUTE_ID_RESUME, T(RESUME_BUTTON), margin + width_of(pause) + PX(8), top.y);
    HWND save_button = button(ui.window, MUTE_ID_SAVE, T(SAVE_BUTTON), 0, top.y);
    int save_width = width_of(save_button) + PX(24);
    SetWindowPos(save_button, NULL, margin + content - save_width, top.y, save_width, PX(28), SWP_NOZORDER);
    SendMessageW(save_button, BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
    top.y += PX(28) + margin;

    /* Size the window so that its inside is exactly as large as the content. */
    RECT outer, client;
    GetWindowRect(ui.window, &outer);
    GetClientRect(ui.window, &client);
    ui.needs = (SIZE){content + 2 * margin, top.y};
    SetWindowPos(ui.window, NULL, 0, 0, ui.needs.cx + (outer.right - outer.left) - client.right,
                 ui.needs.cy + (outer.bottom - outer.top) - client.bottom, SWP_NOMOVE | SWP_NOZORDER);
    for (size_t index = 0; index < COUNT(old); index++)
        if (old[index])
            DeleteObject(old[index]);
}

static bool work_area(RECT *area)
{
    MONITORINFO monitor = {.cbSize = sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromWindow(ui.window, MONITOR_DEFAULTTONEAREST), &monitor))
        return false;
    *area = monitor.rcWork;
    return true;
}

/* Build for a scaling. The window is tall: at 150 % it needs more than a
   1920x1080 screen has beside the taskbar, and Windows would cut the Save
   button off. On a screen too small for it, the controls are laid out for a
   smaller scaling instead, so that every one of them stays reachable. */
static void build_to_fit(int dpi)
{
    bool was_rebuilding = ui.rebuilding;
    ui.rebuilding = true;
    build(dpi);
    RECT area;
    for (int attempt = 0; attempt < 4 && work_area(&area); attempt++) {
        RECT outer, client;
        GetWindowRect(ui.window, &outer);
        GetClientRect(ui.window, &client);
        int wide = area.right - area.left - ((outer.right - outer.left) - client.right);
        int high = area.bottom - area.top - ((outer.bottom - outer.top) - client.bottom);
        if (wide <= 0 || high <= 0 || (ui.needs.cx <= wide && ui.needs.cy <= high))
            break;
        int by_width = MulDiv(ui.dpi, wide, ui.needs.cx), by_height = MulDiv(ui.dpi, high, ui.needs.cy);
        int smaller = (by_width < by_height ? by_width : by_height) - 1;
        if (smaller >= ui.dpi)
            smaller = ui.dpi - 1;
        if (smaller < dpi / 2)
            break;   /* below half size nothing is readable: leave it cut off */
        EnumChildWindows(ui.window, destroy_child, 0);
        memset(ui.pages, 0, sizeof(ui.pages));
        build(smaller);
    }
    ui.rebuilding = was_rebuilding;
}

/* A new window opens in the middle of its screen, clear of the taskbar. */
static void centre(void)
{
    RECT area, outer;
    if (!work_area(&area) || !GetWindowRect(ui.window, &outer))
        return;
    int x = area.left + ((area.right - area.left) - (outer.right - outer.left)) / 2;
    int y = area.top + ((area.bottom - area.top) - (outer.bottom - outer.top)) / 2;
    SetWindowPos(ui.window, NULL, x < area.left ? area.left : x, y < area.top ? area.top : y, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void show_page(int chosen)
{
    for (int page = 0; page < PAGES; page++)
        ShowWindow(ui.pages[page], page == chosen ? SW_SHOW : SW_HIDE);
}

/* Build the window again for another scaling, keeping what was typed. */
static void rebuild(int dpi)
{
    ui.rebuilding = true;
    bool flags[COUNT(FLAGS)];
    char *fields[COUNT(FIELDS)];
    for (size_t index = 0; index < COUNT(FLAGS); index++)
        flags[index] = checked(FLAGS[index]);
    for (size_t index = 0; index < COUNT(FIELDS); index++)
        fields[index] = get_text(FIELDS[index]);
    LRESULT language = SendMessageW(item(MUTE_ID_LANGUAGE), CB_GETCURSEL, 0, 0);
    int page = (int)SendMessageW(ui.tabs, TCM_GETCURSEL, 0, 0);
    EnumChildWindows(ui.window, destroy_child, 0);
    memset(ui.pages, 0, sizeof(ui.pages));
    build_to_fit(dpi);
    for (size_t index = 0; index < COUNT(FLAGS); index++)
        check(FLAGS[index], flags[index]);
    for (size_t index = 0; index < COUNT(FIELDS); index++) {
        set_text(FIELDS[index], fields[index]);
        free(fields[index]);
    }
    SendMessageW(item(MUTE_ID_LANGUAGE), CB_SETCURSEL, (WPARAM)language, 0);
    SendMessageW(ui.tabs, TCM_SETCURSEL, (WPARAM)page, 0);
    show_page(page);
    update_pause_button();
    refresh_status();
    EnableWindow(item(MUTE_ID_START), !ui.busy);
    EnableWindow(item(MUTE_ID_STOP), !ui.busy);
    ui.rebuilding = false;
}

static void open_dictionaries(void)
{
    char *directory = mute_wordlist_dir();
    mute_directory_create(directory);
    wchar_t *wide = mute_wide(directory);
    if ((INT_PTR)ShellExecuteW(ui.window, L"open", wide, NULL, NULL, SW_SHOWNORMAL) <= 32)
        set_text_owned(MUTE_ID_MESSAGE, mute_tr_format(ui.language, MUTE_T_DICTIONARY_FOLDER, "path", directory, NULL));
    free(wide);
    free(directory);
}

static void command(int id, int notification)
{
    switch (id) {
    case MUTE_ID_START:
        start_switch(true);
        break;
    case MUTE_ID_STOP:
        start_switch(false);
        break;
    case MUTE_ID_SAVE:
        if (save(NULL))
            refresh_status();
        break;
    case MUTE_ID_PAUSE: {
        int minutes = 0;
        const char *problem = NULL;
        if (!whole(MUTE_ID_PAUSE_MINUTES, MUTE_PAUSE_MIN, MUTE_PAUSE_MAX, MUTE_T_WIN_PAUSE_INVALID, &minutes, &problem)) {
            set_text_owned(MUTE_ID_MESSAGE, mute_tr_format(ui.language, MUTE_T_SAVE_FAILED, "error", problem, NULL));
            break;
        }
        double until = mute_wall_clock() + minutes * 60.0;
        if (save(&until)) {
            char count[16];
            snprintf(count, sizeof(count), "%d", minutes);
            set_text_owned(MUTE_ID_MESSAGE, mute_tr_format(ui.language, MUTE_T_PAUSED, "minutes", count, NULL));
            refresh_status();
        }
        break;
    }
    case MUTE_ID_RESUME: {
        double ended = 0;
        if (save(&ended)) {
            set_text(MUTE_ID_MESSAGE, T(WIN_RESUMED));
            refresh_status();
        }
        break;
    }
    case MUTE_ID_STATS_RESET: {
        mute_settings settings;
        mute_settings_load(&settings);
        mute_stats_reset(settings.track_stats, mute_day_today());
        mute_settings_free(&settings);
        refresh_stats();
        set_text(MUTE_ID_MESSAGE, T(STATS_RESET_DONE));
        break;
    }
    case MUTE_ID_TEST_BUTTON:
        test_word();
        break;
    case MUTE_ID_OPEN_DICTIONARIES:
        open_dictionaries();
        break;
    case MUTE_ID_PAUSE_MINUTES:
        if (notification == EN_CHANGE)
            update_pause_button();
        break;
    case IDOK:
        /* Enter: check the word when the caret is in the word field, otherwise save. */
        if (GetFocus() == item(MUTE_ID_TEST_WORD))
            test_word();
        else if (save(NULL))
            refresh_status();
        break;
    case IDCANCEL:
        DestroyWindow(ui.window);
        break;
    }
}

static LRESULT CALLBACK page_procedure(HWND page, UINT message, WPARAM wide, LPARAM value)
{
    switch (message) {
    case WM_COMMAND:
    case WM_NOTIFY:
        return SendMessageW(GetParent(page), message, wide, value);
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        /* Texts and check boxes are drawn on the white of the page. */
        SetBkColor((HDC)wide, GetSysColor(COLOR_WINDOW));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }
    return DefWindowProcW(page, message, wide, value);
}

static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wide, LPARAM value)
{
    switch (message) {
    case WM_COMMAND:
        if (ui.tabs && !ui.rebuilding)
            command(LOWORD(wide), HIWORD(wide));
        return 0;
    case WM_NOTIFY:
        if (((const NMHDR *)value)->idFrom == MUTE_ID_TABS && ((const NMHDR *)value)->code == TCN_SELCHANGE)
            show_page((int)SendMessageW(ui.tabs, TCM_GETCURSEL, 0, 0));
        return 0;
    case WM_TIMER:
        if (wide == STATUS_TIMER)
            refresh_status();
        return 0;
    case SWITCHED:
        switched((int)wide, (char *)value);
        return 0;
    case WM_DPICHANGED: {
        /* The window moved to a monitor with another scaling: Windows names
           the new one and where the window should go. */
        const RECT *suggested = (const RECT *)value;
        SetWindowPos(window, NULL, suggested->left, suggested->top, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        if (ui.tabs && !ui.rebuilding && LOWORD(wide) >= 48 && LOWORD(wide) <= 960)
            rebuild(LOWORD(wide));
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wide, value);
}

int mute_settings_window(HINSTANCE instance)
{
    /* One settings window is enough: bring the open one forward. */
    HWND open = FindWindowW(MUTE_SETTINGS_CLASS, NULL);
    if (open) {
        ShowWindow(open, SW_RESTORE);
        SetForegroundWindow(open);
        return 0;
    }
    INITCOMMONCONTROLSEX classes = {sizeof(classes), ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_UPDOWN_CLASS};
    InitCommonControlsEx(&classes);
    memset(&ui, 0, sizeof(ui));
    ui.instance = instance;
    mute_settings settings;
    mute_settings_load(&settings);
    ui.language = mute_language_resolve(settings.ui_language);
    HICON icon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    WNDCLASSW main_class = {.lpfnWndProc = procedure, .hInstance = instance, .lpszClassName = MUTE_SETTINGS_CLASS,
                            .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW), .hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1),
                            .hIcon = icon};
    WNDCLASSW page_class = {.lpfnWndProc = page_procedure, .hInstance = instance, .lpszClassName = L"MuteSettingsPage",
                            .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW), .hbrBackground = (HBRUSH)(COLOR_WINDOW + 1)};
    if (!RegisterClassW(&main_class) || !RegisterClassW(&page_class)) {
        mute_settings_free(&settings);
        return 1;
    }
    ui.window = CreateWindowExW(WS_EX_CONTROLPARENT, MUTE_SETTINGS_CLASS, L"\x0422\x0438\x0448\x0435 / Mute",
                                WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN, CW_USEDEFAULT,
                                CW_USEDEFAULT, 600, 400, NULL, NULL, instance, NULL);
    if (!ui.window) {
        mute_settings_free(&settings);
        return 1;
    }
    build_to_fit(mute_window_dpi(ui.window));
    centre();
    show_settings(&settings);
    mute_settings_free(&settings);
    show_page(0);
    refresh_status();
    SetTimer(ui.window, STATUS_TIMER, STATUS_MS, NULL);
    ShowWindow(ui.window, SW_SHOWNORMAL);
    UpdateWindow(ui.window);
    MSG message;
    while (GetMessageW(&message, NULL, 0, 0) > 0) {
        if (IsDialogMessageW(ui.window, &message))
            continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
