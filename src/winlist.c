#include "winlist.h"

#include <stdlib.h>
#include <string.h>

#include <dwmapi.h>

#define MAX_WINDOWS 1024
#define MAX_PARKED 64

// Showing the Desktop page means getting the screen-filling windows out of the way, and the
// only way Windows offers is to minimize them. These are the ones we minimized: unlike
// windows the user minimized, they keep their page, and come back when swiped to.
typedef struct {
    HWND window;
    RECT rect, frame; // where it was: full rectangle, and the visible frame inside it
    HMONITOR monitor;
} Parked;

static Parked parked[MAX_PARKED];
static int parked_count;

typedef struct {
    HWND items[MAX_WINDOWS];
    int count;
} WindowSet;

// The same test Alt+Tab applies, minimized or not.
static bool is_switchable(HWND h)
{
    if (!IsWindowVisible(h)) return false;

    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (!(ex & WS_EX_APPWINDOW)) {
        if (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return false;
        if (GetWindow(h, GW_OWNER)) return false;
    }
    if (GetWindowTextLengthW(h) == 0) return false;

    BOOL cloaked = FALSE;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    if (cloaked) return false; // on another virtual desktop, or a suspended store app

    WCHAR name[64];
    GetClassNameW(h, name, 64);
    return wcscmp(name, L"Progman") != 0;
}

static BOOL CALLBACK collect(HWND h, LPARAM param)
{
    WindowSet *set = (WindowSet *)param;
    if (set->count < MAX_WINDOWS && !IsIconic(h) && is_switchable(h)) set->items[set->count++] = h;
    return TRUE;
}

static bool contains(const WindowSet *set, HWND h)
{
    for (int i = 0; i < set->count; i++)
        if (set->items[i] == h) return true;
    return false;
}

static bool covers_monitor(HWND h, const MONITORINFO *info)
{
    RECT r;
    return GetWindowRect(h, &r) &&
           r.left <= info->rcMonitor.left && r.top <= info->rcMonitor.top &&
           r.right >= info->rcMonitor.right && r.bottom >= info->rcMonitor.bottom;
}

// When the window's app launched, as a FILETIME. Unreadable (protected) processes sort last.
static long long start_time(HWND h)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);

    long long started = MAXLONGLONG;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process) {
        FILETIME creation, exit, kernel, user;
        if (GetProcessTimes(process, &creation, &exit, &kernel, &user))
            started = ((long long)creation.dwHighDateTime << 32) | creation.dwLowDateTime;
        CloseHandle(process);
    }
    return started;
}

static void forget_parked(HWND h)
{
    for (int i = 0; i < parked_count; i++) {
        if (parked[i].window == h) {
            parked[i] = parked[--parked_count];
            return;
        }
    }
}

void winlist_snapshot(Snapshot *snapshot)
{
    memset(snapshot, 0, sizeof *snapshot);
    snapshot->strip.current = -1;

    // Forget parked windows that were closed, or brought back by hand.
    for (int i = parked_count - 1; i >= 0; i--)
        if (!IsWindow(parked[i].window) || !IsIconic(parked[i].window)) parked[i] = parked[--parked_count];

    static WindowSet all; // top of the z-order first
    all.count = 0;
    EnumWindows(collect, (LPARAM)&all);

    HWND focused = GetAncestor(GetForegroundWindow(), GA_ROOTOWNER);
    HMONITOR monitor;
    if (contains(&all, focused)) {
        monitor = MonitorFromWindow(focused, MONITOR_DEFAULTTONEAREST);
    } else {
        POINT pt = {0, 0};
        GetCursorPos(&pt);
        monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    }

    MONITORINFO info;
    info.cbSize = sizeof info;
    if (!GetMonitorInfoW(monitor, &info)) return;

    WindowInfo *windows = calloc((size_t)all.count + parked_count + 1, sizeof *windows);
    if (!windows) return;
    int count = 0;

    for (int i = 0; i < all.count; i++) {
        HWND h = all.items[i];
        if (MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST) != monitor) continue;
        windows[count].handle = h;
        windows[count].full = IsZoomed(h) || covers_monitor(h, &info);
        windows[count].started = start_time(h);
        count++;
    }
    for (int i = 0; i < parked_count; i++) {
        if (parked[i].monitor != monitor || !is_switchable(parked[i].window)) continue;
        windows[count].handle = parked[i].window;
        windows[count].full = true;
        windows[count].parked = true;
        windows[count].started = start_time(parked[i].window);
        windows[count].park_window = parked[i].rect;
        windows[count].park_frame = parked[i].frame;
        count++;
    }

    strip_build(&snapshot->strip, windows, count, DESKTOP_PAGE);
    free(windows);

    // Normally the taskbar stays put and only the work area slides. A fullscreen window
    // covers the taskbar, so then the whole monitor has to slide.
    snapshot->area = info.rcWork;
    const Strip *strip = &snapshot->strip;
    if (strip->current >= 0 && strip->pages[strip->current].target &&
        covers_monitor(strip->pages[strip->current].target, &info))
        snapshot->area = info.rcMonitor;
}

void winlist_activate(HWND window)
{
    // Async, so a slow app can't hold up our thread in the middle of the glide.
    if (IsIconic(window)) ShowWindowAsync(window, SW_RESTORE);
    forget_parked(window);

    // Windows only lets the process that produced the latest input change the foreground
    // window. An empty mouse event counts, and unlike tapping Alt it can't open menus.
    INPUT nudge;
    ZeroMemory(&nudge, sizeof nudge);
    nudge.type = INPUT_MOUSE;
    SendInput(1, &nudge, sizeof nudge);
    if (SetForegroundWindow(window)) return;

    // Fallback: the Alt tap.
    keybd_event(VK_MENU, 0, 0, 0);
    keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
    SetForegroundWindow(window);
}

void winlist_show_desktop(const Strip *strip, const Page *desktop)
{
    for (int i = 0; i < strip->count; i++) {
        HWND h = strip->pages[i].target;
        RECT rect, frame;
        if (!h || IsIconic(h) || !GetWindowRect(h, &rect)) continue;
        if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof frame))) frame = rect;

        forget_parked(h);
        if (parked_count == MAX_PARKED) continue; // can't remember it, so leave it alone
        parked[parked_count].window = h;
        parked[parked_count].rect = rect;
        parked[parked_count].frame = frame;
        parked[parked_count].monitor = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
        parked_count++;
        ShowWindowAsync(h, SW_SHOWMINNOACTIVE);
    }

    HWND front = desktop->layer_count > 0
        ? desktop->layers[desktop->layer_count - 1].window
        : FindWindowW(L"Progman", NULL);
    if (front) winlist_activate(front);
}
