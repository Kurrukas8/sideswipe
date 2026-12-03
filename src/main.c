// Sideswipe
// Three-finger swipe left/right to move between open apps, macOS style: the screen follows
// your fingers while they are down, and glides to the nearest page when you let go.
// Like Spaces on macOS, every maximized window is a page of its own, and all the smaller
// windows share one Desktop page. Pages sit in a fixed, circular order by launch time.
// Two fingers swiped sideways go back and forward in File Explorer.
//
//   touch     raw touchpad reports -> finger positions
//   gesture   finger positions     -> strip position, flick detection, release glide
//   strip     groups windows into pages
//   winlist   finds the windows; makes a page the real state of the screen
//   overlay   draws the strip with live window thumbnails
//   nav       finger positions     -> two-finger back/forward pull
//   badge     draws the back/forward arrow; tells File Explorer to navigate
//   startup   start at sign-in, first-run note, saved settings
//   settings  the Settings window (sensitivity sliders)
//   main      window, message loop, tray icon, display-synced clock for the glide
//
// The program is entirely event-driven: with no fingers on the touchpad it does not run at all.

#include <stdbool.h>
#include <windows.h>

#include <dwmapi.h>
#include <shellapi.h>

#include "badge.h"
#include "gesture.h"
#include "nav.h"
#include "overlay.h"
#include "settings.h"
#include "startup.h"
#include "touch.h"
#include "winlist.h"

#define APP_NAME     L"Sideswipe"
#define WINDOW_CLASS L"SideswipeWindow"

#define WM_APP_TICK (WM_APP + 1) // one display frame has passed (from the clock thread)
#define WM_APP_TRAY (WM_APP + 2) // mouse activity on the tray icon
#define WM_APP_SETTINGS (WM_APP + 3) // open Settings (sent when Sideswipe is started a second time)
#define WATCHDOG_TIMER 1

enum { MENU_SETTINGS = 1, MENU_STARTUP, MENU_FOLDERS, MENU_PAUSE, MENU_TOUCHPAD, MENU_EXIT };

static HINSTANCE instance;
static HWND window;           // hidden; receives touchpad input and tray messages
static Gesture gesture;       // three fingers: switch apps
static Nav nav;               // two fingers: back and forward in folders
static bool folder_swipe;
static int switch_level, folder_level; // sensitivity, as set in Settings
static Snapshot snapshot;     // the pages of the swipe in progress
static bool have_snapshot;
static bool paused, watchdog_running;
static NOTIFYICONDATAW tray;
static UINT taskbar_created;

// ---- time

static double now(void)
{
    static LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    if (!frequency.QuadPart) QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)frequency.QuadPart;
}

// ---- display clock
// While the release glide runs, a background thread waits on DwmFlush, which returns once
// per display refresh, and posts a tick to the window. A window timer can't do this: it tops
// out around 64 Hz and isn't aligned with the display. The rest of the time the thread sleeps.

static HANDLE clock_running; // manual-reset event
static volatile LONG tick_queued;

static DWORD WINAPI clock_thread(void *unused)
{
    (void)unused;
    for (;;) {
        WaitForSingleObject(clock_running, INFINITE);

        double before = now();
        DwmFlush();
        // DwmFlush returns at once when there is nothing to wait for (display off, some
        // remote sessions). Don't spin in that case.
        if (now() - before < 0.001) Sleep(8);

        // Skip a beat rather than queue up ticks if the main thread is busy.
        if (WaitForSingleObject(clock_running, 0) == WAIT_OBJECT_0 && InterlockedExchange(&tick_queued, 1) == 0)
            PostMessageW(window, WM_APP_TICK, 0, 0);
    }
}

// ---- what the gesture drives

static bool surface_begin(void *ctx, int *count, int *current)
{
    (void)ctx;
    overlay_dismiss();
    if (have_snapshot) strip_free(&snapshot.strip);
    winlist_snapshot(&snapshot);
    have_snapshot = true;

    *count = snapshot.strip.count;
    *current = snapshot.strip.current;
    if (*count < 2 || *current < 0) return false;

    overlay_open(&snapshot.area, &snapshot.strip);
    return true;
}

static void surface_render(void *ctx, double position)
{
    (void)ctx;
    overlay_render(position);
}

static void surface_commit(void *ctx, int index)
{
    (void)ctx;
    const Page *page = &snapshot.strip.pages[index];
    if (page->target) winlist_activate(page->target);
    else winlist_show_desktop(&snapshot.strip, page);
    overlay_stay_on_top();
}

static void surface_end(void *ctx)
{
    (void)ctx;
    overlay_dismiss();
}

static void surface_animate(void *ctx, bool on)
{
    (void)ctx;
    if (on) SetEvent(clock_running);
    else ResetEvent(clock_running);
}

static void on_touch_frame(const Contact *contacts, int count, int pad_width)
{
    bool idle = gesture_idle(&gesture) && nav_idle(&nav);
    if (paused && idle) return;

    double time = now();
    gesture_frame(&gesture, contacts, count, pad_width, time);
    if (folder_swipe || !nav_idle(&nav)) nav_frame(&nav, contacts, count, pad_width, time);

    idle = gesture_idle(&gesture) && nav_idle(&nav);
    if (!idle && !watchdog_running) {
        SetTimer(window, WATCHDOG_TIMER, 100, NULL); // safety net; only runs during a gesture
        watchdog_running = true;
    }
}

// ---- settings

static void apply_sensitivity(void)
{
    gesture.pad_fraction = PAD_FRACTION_PER_PAGE / sensitivity_factor(switch_level);
    nav.pad_fraction = NAV_PAD_FRACTION / sensitivity_factor(folder_level);
}

static void on_settings_changed(int new_switch_level, int new_folder_level)
{
    if (new_switch_level == switch_level && new_folder_level == folder_level) return;
    switch_level = new_switch_level;
    folder_level = new_folder_level;
    apply_sensitivity();
    setting_set_sensitivity(switch_level, folder_level);
}

static void open_settings(void)
{
    settings_show(instance, switch_level, folder_level, on_settings_changed);
}

// ---- tray icon

static void tray_add(void)
{
    tray.cbSize = sizeof tray;
    tray.hWnd = window;
    tray.uID = 1;
    tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    tray.uCallbackMessage = WM_APP_TRAY;
    if (!tray.hIcon) {
        tray.hIcon = LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
        if (!tray.hIcon) tray.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    }
    lstrcpynW(tray.szTip, paused ? APP_NAME L" (paused)" : APP_NAME, ARRAYSIZE(tray.szTip));
    Shell_NotifyIconW(NIM_ADD, &tray);
}

static void tray_update_tip(void)
{
    lstrcpynW(tray.szTip, paused ? APP_NAME L" (paused)" : APP_NAME, ARRAYSIZE(tray.szTip));
    Shell_NotifyIconW(NIM_MODIFY, &tray);
}

static void open_touchpad_settings(void)
{
    ShellExecuteW(NULL, L"open", L"ms-settings:devices-touchpad", NULL, NULL, SW_SHOWNORMAL);
}

static void tray_menu(void)
{
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, MENU_SETTINGS, L"Settings\x2026");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING | (startup_enabled() ? MF_CHECKED : 0), MENU_STARTUP, L"Start at sign-in");
    AppendMenuW(menu, MF_STRING | (folder_swipe ? MF_CHECKED : 0), MENU_FOLDERS,
                L"Two-finger back and forward in folders");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING | (paused ? MF_CHECKED : 0), MENU_PAUSE, L"Pause");
    AppendMenuW(menu, MF_STRING, MENU_TOUCHPAD, L"Touchpad settings\x2026");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, MENU_EXIT, L"Exit");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(window); // so the menu closes when you click elsewhere
    int choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, 0, window, NULL);
    PostMessageW(window, WM_NULL, 0, 0);
    DestroyMenu(menu);

    switch (choice) {
    case MENU_SETTINGS:
        open_settings();
        break;
    case MENU_STARTUP:
        startup_set(!startup_enabled());
        break;
    case MENU_FOLDERS:
        folder_swipe = !folder_swipe;
        setting_set_folder_swipe(folder_swipe);
        break;
    case MENU_PAUSE:
        paused = !paused;
        tray_update_tip();
        break;
    case MENU_TOUCHPAD:
        open_touchpad_settings();
        break;
    case MENU_EXIT:
        DestroyWindow(window);
        break;
    }
}

// ---- first run

static void first_run(void)
{
    if (startup_first_run_done()) return;

    int answer = MessageBoxW(NULL,
        L"Start Sideswipe automatically when you sign in to Windows?\n\n"
        L"Sideswipe runs quietly in the system tray, next to the clock. "
        L"Right-click its icon there for settings, or to change this later.",
        APP_NAME, MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND);
    startup_set(answer == IDYES);
    startup_mark_first_run_done();

    if (startup_windows_swipe_enabled()) {
        answer = MessageBoxW(NULL,
            L"Windows' own three-finger swipe is still switched on, and it will fight with Sideswipe.\n\n"
            L"Open Touchpad settings now? Under \x201CThree-finger gestures\x201D, set Swipes to \x201CNothing\x201D.",
            APP_NAME, MB_YESNO | MB_ICONINFORMATION | MB_SETFOREGROUND);
        if (answer == IDYES) open_touchpad_settings();
    }
}

// ---- window

static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_INPUT:
        touch_handle_input((HRAWINPUT)lparam, on_touch_frame);
        break; // DefWindowProc must still see it, to release the input

    case WM_APP_TICK:
        InterlockedExchange(&tick_queued, 0);
        gesture_tick(&gesture, now());
        return 0;

    case WM_TIMER:
        if (wparam == WATCHDOG_TIMER) {
            gesture_watchdog(&gesture, now());
            nav_watchdog(&nav, now());
            if (gesture_idle(&gesture) && nav_idle(&nav)) {
                KillTimer(window, WATCHDOG_TIMER);
                watchdog_running = false;
            }
            return 0;
        }
        break;

    case WM_APP_TRAY:
        if (lparam == WM_RBUTTONUP || lparam == WM_LBUTTONUP) tray_menu();
        return 0;

    case WM_APP_SETTINGS:
        open_settings();
        return 0;

    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE; // a click on the overlay must not steal focus

    case WM_DESTROY:
        if (hwnd == window) {
            Shell_NotifyIconW(NIM_DELETE, &tray);
            PostQuitMessage(0);
        }
        return 0;

    default:
        // Explorer restarted: the tray is new and our icon is gone from it.
        if (message == taskbar_created && taskbar_created != 0) tray_add();
        break;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

static HWND create_window(const WCHAR *title, DWORD ex_style)
{
    return CreateWindowExW(ex_style, WINDOW_CLASS, title, WS_POPUP, 0, 0, 0, 0, NULL, NULL, instance, NULL);
}

// Lets the tray menu follow the system's dark mode. Undocumented but long-stable; skipped
// quietly if it is ever missing.
static void allow_dark_menus(void)
{
    HMODULE uxtheme = LoadLibraryExW(L"uxtheme.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!uxtheme) return;
    typedef int (WINAPI *SetPreferredAppMode)(int);
    SetPreferredAppMode set_mode = (SetPreferredAppMode)(void *)GetProcAddress(uxtheme, MAKEINTRESOURCEA(135));
    if (set_mode) set_mode(1); // follow the system setting
}

static bool has_flag(const WCHAR *command_line, const WCHAR *flag)
{
    return command_line && wcsstr(command_line, flag) != NULL;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE previous, PWSTR command_line, int show)
{
    (void)previous;
    (void)show;
    instance = inst;

    if (has_flag(command_line, L"--uninstall")) {
        startup_uninstall();
        return 0;
    }
    // Started by Windows at sign-in: never show a dialog.
    bool background = has_flag(command_line, L"--background");

    HANDLE single = CreateMutexW(NULL, TRUE, L"Local\\Sideswipe.Running");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        // Already running. Starting it again by hand opens Settings in the running copy.
        HWND running = background ? NULL : FindWindowW(WINDOW_CLASS, APP_NAME);
        if (running) {
            DWORD process = 0;
            GetWindowThreadProcessId(running, &process);
            AllowSetForegroundWindow(process); // let its window come to the front
            PostMessageW(running, WM_APP_SETTINGS, 0, 0);
        }
        return 0;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); // work in real pixels
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);       // stay responsive under load
    allow_dark_menus();

    WNDCLASSEXW cls;
    ZeroMemory(&cls, sizeof cls);
    cls.cbSize = sizeof cls;
    cls.lpfnWndProc = window_proc;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
    cls.hbrBackground = CreateSolidBrush(RGB(24, 24, 24)); // only seen if the desktop backdrop is unavailable
    cls.lpszClassName = WINDOW_CLASS;

    HWND overlay_window = NULL, badge_window = NULL;
    bool ok = RegisterClassExW(&cls) != 0;
    ok = ok && (window = create_window(APP_NAME, WS_EX_TOOLWINDOW)) != NULL;
    ok = ok && (overlay_window = create_window(APP_NAME L" overlay", WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST)) != NULL;
    ok = ok && (badge_window = create_window(APP_NAME L" arrow", WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST |
                                                                  WS_EX_LAYERED | WS_EX_TRANSPARENT)) != NULL;
    ok = ok && (clock_running = CreateEventW(NULL, TRUE, FALSE, NULL)) != NULL;
    ok = ok && touch_register(window);
    HANDLE thread = ok ? CreateThread(NULL, 0, clock_thread, NULL, 0, NULL) : NULL;
    if (!thread) {
        if (!background)
            MessageBoxW(NULL, L"Sideswipe could not start.\n\nIt needs Windows 10 or 11 and a precision touchpad.",
                        APP_NAME, MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
        return 1;
    }
    CloseHandle(thread);

    overlay_init(overlay_window);
    Surface surface = {NULL, surface_begin, surface_render, surface_commit, surface_end, surface_animate};
    gesture_init(&gesture, surface);

    badge_init(badge_window);
    NavSurface nav_surface = {NULL, badge_begin, badge_progress, badge_finish};
    nav_init(&nav, nav_surface);
    folder_swipe = setting_folder_swipe();
    switch_level = setting_switch_sensitivity();
    folder_level = setting_folder_sensitivity();
    apply_sensitivity();

    startup_refresh_path();
    taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    tray_add();
    if (!background) first_run();

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (settings_handle_message(&msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
