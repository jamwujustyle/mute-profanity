/* The cooldown screen: one borderless window over every monitor.

   The keys and mouse presses themselves are withheld by the guard; these
   windows only say why nothing happens. They never take the focus, so the
   text field the user was typing in is still the active one afterwards. The
   screen stays English on purpose, like the one on Linux. */
#include <math.h>
#include <stdio.h>

#include "app.h"
#include "../core/matcher.h"

enum { MAX_SCREENS = 16, TIMER = 1, TICK_MS = 100 };

static struct {
    HWND windows[MAX_SCREENS];
    RECT blocks[MAX_SCREENS];   /* where the text is, to repaint only that */
    size_t count;
    double duration, deadline, left;
    mute_overlay_clock clock;
    void *context;
    bool registered;
} overlay;

static const COLORREF BACKGROUND = RGB(0x18, 0x27, 0x1f), TEXT = RGB(0xf2, 0xf6, 0xf2), FAINT = RGB(0xb9, 0xc9, 0xbe),
                      TRACK = RGB(0x2c, 0x42, 0x36), FILL = RGB(0x8f, 0xd1, 0xa3);

static double own_clock(void *context)
{
    (void)context;
    return overlay.deadline - mute_monotonic();
}

static HFONT font(int points, int dpi, bool bold)
{
    return CreateFontW(-MulDiv(points, dpi, 72), 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

/* Draw one line of the block, or only measure it; returns its height. */
static int line(HDC dc, HFONT face, COLORREF color, const wchar_t *text, int x, int y, int width, bool draw, int *widest)
{
    HGDIOBJ previous = SelectObject(dc, face);
    RECT area = {x, y, x + width, y};
    DrawTextW(dc, text, -1, &area, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    if (widest && area.right - area.left > *widest)
        *widest = area.right - area.left;
    if (draw) {
        SetTextColor(dc, color);
        DrawTextW(dc, text, -1, &area, DT_WORDBREAK | DT_NOPREFIX);
    }
    SelectObject(dc, previous);
    return area.bottom - area.top;
}

static void fill(HDC dc, int left, int top, int right, int bottom, COLORREF color)
{
    RECT area = {left, top, right, bottom};
    SetBkColor(dc, color);
    ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &area, NULL, 0, NULL);
}

/* The whole screen, in window coordinates; `block` receives where the text is. */
static void draw(HWND window, HDC dc, RECT *block)
{
    RECT client;
    GetClientRect(window, &client);
    int dpi = mute_window_dpi(window), width = client.right, height = client.bottom;
#define SCALE(value) MulDiv(value, dpi, 96)
    fill(dc, 0, 0, width, height, BACKGROUND);
    SetBkMode(dc, TRANSPARENT);
    HFONT title = font(32, dpi, true), body = font(13, dpi, false), small = font(10, dpi, false);
    int seconds = (int)ceil(overlay.left > 0 ? overlay.left : 0);
    wchar_t countdown[64];
    _snwprintf(countdown, 64, L"Try again in %d %ls.", seconds, seconds == 1 ? L"second" : L"seconds");
    static const wchar_t *const HEADING = L"Watch your language.";
    static const wchar_t *const MESSAGE = L"Profanity blocked. Take a breath and rephrase.";
    static const wchar_t *const HINT = L"Emergency pause: Ctrl+Shift+F12";
    int wrap = width - SCALE(80) > SCALE(240) ? width - SCALE(80) : SCALE(240);
    int bar = width - SCALE(80) < SCALE(500) ? width - SCALE(80) : SCALE(500), bar_height = SCALE(8);
    for (int pass = 0, x = 0, y = 0; pass < 2; pass++) {
        bool paint = pass == 1;
        int widest = bar, top = y;
        y += line(dc, title, TEXT, HEADING, x, y, wrap, paint, &widest) + SCALE(25);
        y += line(dc, body, TEXT, MESSAGE, x, y, wrap, paint, &widest) + SCALE(25);
        y += line(dc, body, TEXT, countdown, x, y, wrap, paint, &widest) + SCALE(20);
        if (paint) {
            double done = overlay.duration > 0 ? 1 - overlay.left / overlay.duration : 1;
            done = done < 0 ? 0 : done > 1 ? 1 : done;
            fill(dc, x, y, x + block->right - block->left, y + bar_height, TRACK);
            fill(dc, x, y, x + (int)((block->right - block->left) * done), y + bar_height, FILL);
        }
        y += bar_height + SCALE(20);
        y += line(dc, small, FAINT, HINT, x, y, wrap, paint, &widest);
        if (!paint) {
            /* Measured: centre the block and paint it on the second pass. */
            int block_height = y - top;
            x = (width - widest) / 2;
            y = (height - block_height) / 2;
            SetRect(block, x, y, x + widest, y + block_height);
        }
    }
#undef SCALE
    DeleteObject(title);
    DeleteObject(body);
    DeleteObject(small);
}

static size_t index_of(HWND window)
{
    for (size_t index = 0; index < overlay.count; index++)
        if (overlay.windows[index] == window)
            return index;
    return 0;
}

static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wide, LPARAM value)
{
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint;
        HDC target = BeginPaint(window, &paint);
        int width = paint.rcPaint.right - paint.rcPaint.left, height = paint.rcPaint.bottom - paint.rcPaint.top;
        if (width > 0 && height > 0) {
            /* Drawn off screen and copied in one step, so the countdown never flickers. */
            HDC dc = CreateCompatibleDC(target);
            HBITMAP bitmap = CreateCompatibleBitmap(target, width, height);
            HGDIOBJ previous = SelectObject(dc, bitmap);
            SetViewportOrgEx(dc, -paint.rcPaint.left, -paint.rcPaint.top, NULL);
            draw(window, dc, &overlay.blocks[index_of(window)]);
            SetViewportOrgEx(dc, 0, 0, NULL);
            BitBlt(target, paint.rcPaint.left, paint.rcPaint.top, width, height, dc, 0, 0, SRCCOPY);
            SelectObject(dc, previous);
            DeleteObject(bitmap);
            DeleteDC(dc);
        }
        EndPaint(window, &paint);
        return 0;
    }
    case WM_TIMER:
        overlay.left = overlay.clock(overlay.context);
        if (overlay.left <= 0) {
            mute_overlay_hide();
            return 0;
        }
        for (size_t index = 0; index < overlay.count; index++)
            InvalidateRect(overlay.windows[index], &overlay.blocks[index], FALSE);
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_CLOSE:
        return 0;   /* only the end of the cooldown closes it */
    }
    return DefWindowProcW(window, message, wide, value);
}

static BOOL CALLBACK add_monitor(HMONITOR monitor, HDC dc, RECT *area, LPARAM instance)
{
    (void)monitor;
    (void)dc;
    if (overlay.count == MAX_SCREENS)
        return FALSE;
    HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, MUTE_COOLDOWN_CLASS,
                                  L"Watch your language.", WS_POPUP, area->left, area->top, area->right - area->left,
                                  area->bottom - area->top, NULL, NULL, (HINSTANCE)instance, NULL);
    if (window) {
        SetRect(&overlay.blocks[overlay.count], 0, 0, area->right - area->left, area->bottom - area->top);
        overlay.windows[overlay.count++] = window;
    }
    return TRUE;
}

bool mute_overlay_visible(void) { return overlay.count > 0; }

void mute_overlay_hide(void)
{
    if (overlay.count)
        KillTimer(overlay.windows[0], TIMER);
    size_t count = overlay.count;
    overlay.count = 0;
    for (size_t index = 0; index < count; index++)
        DestroyWindow(overlay.windows[index]);
}

bool mute_overlay_show(HINSTANCE instance, double seconds, bool beep, mute_overlay_clock clock, void *context)
{
    mute_overlay_hide();
    if (!(seconds > 0))
        return false;
    if (!overlay.registered) {
        WNDCLASSW class = {.lpfnWndProc = procedure, .hInstance = instance, .lpszClassName = MUTE_COOLDOWN_CLASS,
                           .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW)};
        if (!RegisterClassW(&class))
            return false;
        overlay.registered = true;
    }
    overlay.duration = overlay.left = seconds > 60 ? 60 : seconds;
    overlay.deadline = mute_monotonic() + overlay.duration;
    overlay.clock = clock ? clock : own_clock;
    overlay.context = context;
    EnumDisplayMonitors(NULL, NULL, add_monitor, (LPARAM)instance);
    if (!overlay.count) {
        RECT whole = {GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
        whole.right = whole.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        whole.bottom = whole.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
        add_monitor(NULL, NULL, &whole, (LPARAM)instance);
    }
    if (!overlay.count)
        return false;
    for (size_t index = 0; index < overlay.count; index++)
        SetWindowPos(overlay.windows[index], HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetTimer(overlay.windows[0], TIMER, TICK_MS, NULL);
    if (beep)
        MessageBeep(MB_ICONEXCLAMATION);
    return true;
}

int mute_overlay_preview(HINSTANCE instance, double seconds)
{
    if (!mute_overlay_show(instance, seconds, false, NULL, NULL))
        return 1;
    MSG message;
    while (mute_overlay_visible() && GetMessageW(&message, NULL, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
