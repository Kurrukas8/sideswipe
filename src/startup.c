#include "startup.h"

#include <windows.h>

#include "gesture.h"

#define APP_NAME     L"Sideswipe"
#define APP_KEY      L"Software\\Sideswipe"
#define RUN_KEY      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
// Where Task Manager's "Startup apps" page records an entry the user switched off there.
#define APPROVED_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run"
#define TOUCHPAD_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\PrecisionTouchPad"

// The command Windows runs at sign-in: this exe, started silently.
static bool run_command(WCHAR *command, DWORD capacity)
{
    WCHAR path[MAX_PATH];
    DWORD length = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return false;
    if (length + 16 > capacity) return false;
    wsprintfW(command, L"\"%s\" --background", path);
    return true;
}

static bool read_run_entry(WCHAR *value, DWORD capacity_bytes)
{
    DWORD size = capacity_bytes;
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, APP_NAME, RRF_RT_REG_SZ, NULL, value, &size) == ERROR_SUCCESS;
}

bool startup_enabled(void)
{
    WCHAR value[MAX_PATH + 32];
    if (!read_run_entry(value, sizeof value)) return false;

    // The entry can exist but be switched off in Task Manager: the first byte is then odd.
    BYTE approved[16];
    DWORD size = sizeof approved;
    if (RegGetValueW(HKEY_CURRENT_USER, APPROVED_KEY, APP_NAME, RRF_RT_REG_BINARY, NULL, approved, &size)
            == ERROR_SUCCESS && size > 0 && (approved[0] & 1))
        return false;
    return true;
}

void startup_set(bool enabled)
{
    if (!enabled) {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, APP_NAME);
        return;
    }

    WCHAR command[MAX_PATH + 32];
    if (!run_command(command, MAX_PATH + 32)) return;
    RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, APP_NAME, REG_SZ, command,
                    (DWORD)((lstrlenW(command) + 1) * sizeof(WCHAR)));
    // Clear an earlier "disabled" mark from Task Manager, or the entry would stay off.
    RegDeleteKeyValueW(HKEY_CURRENT_USER, APPROVED_KEY, APP_NAME);
}

void startup_refresh_path(void)
{
    WCHAR current[MAX_PATH + 32], command[MAX_PATH + 32];
    if (!read_run_entry(current, sizeof current) || !run_command(command, MAX_PATH + 32)) return;
    if (lstrcmpiW(current, command) != 0)
        RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, APP_NAME, REG_SZ, command,
                        (DWORD)((lstrlenW(command) + 1) * sizeof(WCHAR)));
}

bool startup_first_run_done(void)
{
    DWORD value = 0, size = sizeof value;
    return RegGetValueW(HKEY_CURRENT_USER, APP_KEY, L"FirstRunDone", RRF_RT_REG_DWORD, NULL, &value, &size)
               == ERROR_SUCCESS && value != 0;
}

void startup_mark_first_run_done(void)
{
    DWORD value = 1;
    RegSetKeyValueW(HKEY_CURRENT_USER, APP_KEY, L"FirstRunDone", REG_DWORD, &value, sizeof value);
}

bool setting_folder_swipe(void)
{
    DWORD value = 1, size = sizeof value;
    if (RegGetValueW(HKEY_CURRENT_USER, APP_KEY, L"FolderSwipe", RRF_RT_REG_DWORD, NULL, &value, &size)
            != ERROR_SUCCESS)
        return true;
    return value != 0;
}

void setting_set_folder_swipe(bool enabled)
{
    DWORD value = enabled ? 1 : 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, APP_KEY, L"FolderSwipe", REG_DWORD, &value, sizeof value);
}

static int read_level(const WCHAR *name)
{
    DWORD value = 0, size = sizeof value;
    if (RegGetValueW(HKEY_CURRENT_USER, APP_KEY, name, RRF_RT_REG_DWORD, NULL, &value, &size) != ERROR_SUCCESS ||
        value < SENSITIVITY_MIN || value > SENSITIVITY_MAX)
        return SENSITIVITY_DEFAULT;
    return (int)value;
}

int setting_switch_sensitivity(void)
{
    return read_level(L"SwitchSensitivity");
}

int setting_folder_sensitivity(void)
{
    return read_level(L"FolderSensitivity");
}

void setting_set_sensitivity(int switch_level, int folder_level)
{
    DWORD value = (DWORD)switch_level;
    RegSetKeyValueW(HKEY_CURRENT_USER, APP_KEY, L"SwitchSensitivity", REG_DWORD, &value, sizeof value);
    value = (DWORD)folder_level;
    RegSetKeyValueW(HKEY_CURRENT_USER, APP_KEY, L"FolderSensitivity", REG_DWORD, &value, sizeof value);
}

bool startup_windows_swipe_enabled(void)
{
    DWORD value = 0, size = sizeof value;
    return RegGetValueW(HKEY_CURRENT_USER, TOUCHPAD_KEY, L"ThreeFingerSlideEnabled", RRF_RT_REG_DWORD, NULL,
                        &value, &size) == ERROR_SUCCESS && value != 0;
}

void startup_uninstall(void)
{
    RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, APP_NAME);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, APPROVED_KEY, APP_NAME);
    RegDeleteTreeW(HKEY_CURRENT_USER, APP_KEY);
    RegDeleteKeyW(HKEY_CURRENT_USER, APP_KEY);
}
