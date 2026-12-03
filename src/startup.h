// Everything Sideswipe keeps in the registry: the "start at sign-in" entry, a note that the
// first-run question has been asked, and a few settings. All of it is per-user and removed by
// --uninstall.
#pragma once
#include <stdbool.h>

// Whether Windows will start Sideswipe at sign-in.
bool startup_enabled(void);
void startup_set(bool enabled);

// If the exe has been moved since start-at-sign-in was switched on, point the entry at the
// new location.
void startup_refresh_path(void);

bool startup_first_run_done(void);
void startup_mark_first_run_done(void);

// Whether two-finger swipes go back and forward in File Explorer. On unless switched off.
bool setting_folder_swipe(void);
void setting_set_folder_swipe(bool enabled);

// Sensitivity levels chosen in Settings (see gesture.h for the range).
int setting_switch_sensitivity(void);
int setting_folder_sensitivity(void);
void setting_set_sensitivity(int switch_level, int folder_level);

// True if Windows' own three-finger swipe is still switched on (it fights with ours).
bool startup_windows_swipe_enabled(void);

// Removes every registry entry Sideswipe has made.
void startup_uninstall(void);
