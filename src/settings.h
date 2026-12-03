// The Settings window: one sensitivity slider for each gesture.
#pragma once
#include <stdbool.h>
#include <windows.h>

// Called whenever a slider moves, with both levels (see gesture.h for the range).
typedef void (*SettingsChanged)(int switch_level, int folder_level);

// Opens the window showing the given levels, or brings it to the front if it is already open.
void settings_show(HINSTANCE instance, int switch_level, int folder_level, SettingsChanged on_change);

// Give every message from the message loop a chance here first, so Tab, the arrow keys and
// Esc work in the window. True if the message was used up.
bool settings_handle_message(MSG *message);
