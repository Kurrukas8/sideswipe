// Finds the windows on the current monitor, groups them into pages, and makes a page the
// real state of the screen.
#pragma once
#include <windows.h>

#include "strip.h"

// Give the smaller windows a shared Desktop page. With this off, swipes only move between
// screen-filling windows and never touch the others.
#define DESKTOP_PAGE 1

// The pages a swipe moves through, captured once at the start of a gesture.
typedef struct {
    Strip strip;
    RECT area; // the part of the screen that slides, in screen pixels
} Snapshot;

// Builds the strip for one monitor: the one showing the focused window, or else the one
// under the pointer. Free snapshot->strip with strip_free.
void winlist_snapshot(Snapshot *snapshot);

// Gives focus to a page's window, bringing it back first if we had parked it.
void winlist_activate(HWND window);

// Clears the screen-filling windows away so the Desktop page's windows are what is left,
// and focuses the frontmost of them (or the desktop itself, if there are none).
void winlist_show_desktop(const Strip *strip, const Page *desktop);
