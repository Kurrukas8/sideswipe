#include "settings.h"

#include <commctrl.h>

#include "gesture.h"

#define SETTINGS_CLASS L"SideswipeSettings"

// Sizes below are for 100% scaling and are scaled up for the monitor's setting.
#define CLIENT_WIDTH  400
#define CLIENT_HEIGHT 262

enum { ID_SWITCH = 100, ID_FOLDER, ID_HINT, ID_RESET };

static HWND dialog, switch_bar, folder_bar;
static HFONT font, heading_font;
static SettingsChanged changed;
static UINT dpi = 96;

static int px(int size)
{
    return MulDiv(size, (int)dpi, 96);
}

static HWND add(const WCHAR *cls, const WCHAR *text, DWORD style, int x, int y, int w, int h, int id, HFONT f)
{
    HWND control = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(w), px(h), dialog,
                                   (HMENU)(INT_PTR)id, (HINSTANCE)GetWindowLongPtrW(dialog, GWLP_HINSTANCE), NULL);
    if (control) SendMessageW(control, WM_SETFONT, (WPARAM)f, TRUE);
    return control;
}

// One slider with "Low" and "High" at its ends.
static HWND add_slider(int y, int id, int level)
{
    add(L"STATIC", L"Low", SS_LEFT, 24, y + 6, 36, 20, -1, font);
    add(L"STATIC", L"High", SS_RIGHT, 340, y + 6, 36, 20, -1, font);
    HWND bar = add(TRACKBAR_CLASSW, L"", WS_TABSTOP | TBS_HORZ | TBS_AUTOTICKS, 62, y, 276, 32, id, font);
    SendMessageW(bar, TBM_SETRANGE, TRUE, MAKELPARAM(SENSITIVITY_MIN, SENSITIVITY_MAX));
    SendMessageW(bar, TBM_SETPAGESIZE, 0, 1);
    SendMessageW(bar, TBM_SETPOS, TRUE, level);
    return bar;
}

static void build(int switch_level, int folder_level)
{
    NONCLIENTMETRICSW metrics;
    metrics.cbSize = sizeof metrics;
    if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof metrics, &metrics, 0, dpi)) {
        font = CreateFontIndirectW(&metrics.lfMessageFont);
        metrics.lfMessageFont.lfWeight = FW_SEMIBOLD;
        heading_font = CreateFontIndirectW(&metrics.lfMessageFont);
    }

    add(L"STATIC", L"Switching apps (three fingers)", SS_LEFT, 24, 20, 352, 20, -1, heading_font);
    switch_bar = add_slider(44, ID_SWITCH, switch_level);

    add(L"STATIC", L"Back and forward in folders (two fingers)", SS_LEFT, 24, 96, 352, 20, -1, heading_font);
    folder_bar = add_slider(120, ID_FOLDER, folder_level);

    add(L"STATIC", L"Higher sensitivity means less finger travel. Changes apply straight away.", SS_LEFT,
        24, 170, 352, 36, ID_HINT, font);

    add(L"BUTTON", L"Reset", WS_TABSTOP | BS_PUSHBUTTON, 24, 214, 88, 28, ID_RESET, font);
    add(L"BUTTON", L"Close", WS_TABSTOP | BS_DEFPUSHBUTTON, 288, 214, 88, 28, IDOK, font);
}

static void notify(void)
{
    if (changed)
        changed((int)SendMessageW(switch_bar, TBM_GETPOS, 0, 0), (int)SendMessageW(folder_bar, TBM_GETPOS, 0, 0));
}

static LRESULT CALLBACK settings_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_HSCROLL:
        notify();
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case ID_RESET:
            SendMessageW(switch_bar, TBM_SETPOS, TRUE, SENSITIVITY_DEFAULT);
            SendMessageW(folder_bar, TBM_SETPOS, TRUE, SENSITIVITY_DEFAULT);
            notify();
            return 0;
        case IDOK:
        case IDCANCEL: // Esc
            DestroyWindow(hwnd);
            return 0;
        }
        break;

    case WM_CTLCOLORSTATIC: {
        // Labels and sliders sit on the window's plain background; the hint is greyed.
        HDC dc = (HDC)wparam;
        SetBkColor(dc, GetSysColor(COLOR_WINDOW));
        SetTextColor(dc, GetSysColor(GetDlgCtrlID((HWND)lparam) == ID_HINT ? COLOR_GRAYTEXT : COLOR_WINDOWTEXT));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }

    case WM_DESTROY:
        dialog = NULL;
        if (font) DeleteObject(font);
        if (heading_font) DeleteObject(heading_font);
        font = heading_font = NULL;
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

void settings_show(HINSTANCE instance, int switch_level, int folder_level, SettingsChanged on_change)
{
    if (dialog) {
        if (IsIconic(dialog)) ShowWindow(dialog, SW_RESTORE);
        SetForegroundWindow(dialog);
        return;
    }

    static bool registered;
    if (!registered) {
        INITCOMMONCONTROLSEX controls = {sizeof controls, ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&controls);

        WNDCLASSEXW cls;
        ZeroMemory(&cls, sizeof cls);
        cls.cbSize = sizeof cls;
        cls.lpfnWndProc = settings_proc;
        cls.hInstance = instance;
        cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
        cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
        cls.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
        cls.lpszClassName = SETTINGS_CLASS;
        if (!RegisterClassExW(&cls)) return;
        registered = true;
    }

    // Open in the middle of the screen the pointer is on, sized for that screen's scaling.
    POINT pointer = {0, 0};
    GetCursorPos(&pointer);
    MONITORINFO monitor;
    monitor.cbSize = sizeof monitor;
    if (!GetMonitorInfoW(MonitorFromPoint(pointer, MONITOR_DEFAULTTONEAREST), &monitor)) return;

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    dialog = CreateWindowExW(0, SETTINGS_CLASS, L"Sideswipe settings", style, monitor.rcWork.left, monitor.rcWork.top,
                             0, 0, NULL, NULL, instance, NULL);
    if (!dialog) return;
    changed = on_change;
    dpi = GetDpiForWindow(dialog);

    RECT frame = {0, 0, px(CLIENT_WIDTH), px(CLIENT_HEIGHT)};
    AdjustWindowRectExForDpi(&frame, style, FALSE, 0, dpi);
    int width = frame.right - frame.left, height = frame.bottom - frame.top;
    SetWindowPos(dialog, NULL,
                 (monitor.rcWork.left + monitor.rcWork.right - width) / 2,
                 (monitor.rcWork.top + monitor.rcWork.bottom - height) / 2,
                 width, height, SWP_NOZORDER | SWP_NOACTIVATE);

    build(switch_level, folder_level);
    ShowWindow(dialog, SW_SHOWNORMAL);
    SetForegroundWindow(dialog);
    SetFocus(switch_bar);
}

bool settings_handle_message(MSG *message)
{
    return dialog && IsDialogMessageW(dialog, message);
}
