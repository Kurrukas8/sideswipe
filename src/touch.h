// Reads raw HID reports from precision touchpads and turns them into frames: the fingers
// currently touching the pad, plus the pad's width in the same units as Contact.x.
#pragma once
#include <stdbool.h>
#include <windows.h>

#include "gesture.h"

typedef void (*TouchFrameFn)(const Contact *contacts, int count, int pad_width);

// Asks Windows to send touchpad reports to `window` as WM_INPUT messages, even while other
// apps have focus.
bool touch_register(HWND window);

// Call for every WM_INPUT message, with its lParam. Calls `on_frame` once per complete frame.
void touch_handle_input(HRAWINPUT input, TouchFrameFn on_frame);
