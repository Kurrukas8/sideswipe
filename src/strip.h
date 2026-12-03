// Lays windows out the way macOS lays out Spaces: every screen-filling window gets a page of
// its own, and all the smaller windows share one Desktop page, the first in the strip.
// Pure logic (it only borrows the HWND and RECT types), so it can be tested without real windows.
#pragma once
#include <stdbool.h>
#include <windows.h>

// One window drawn on a page. `parked` is set for a window that is not on screen right now
// (see winlist.h); park_window and park_frame say where it will be when it comes back: its
// full rectangle, and the visible frame inside it.
typedef struct {
    HWND window;
    bool parked;
    RECT park_window, park_frame;
} Layer;

// One stop along the swipe. `target` is the window that gets focus there; the Desktop page
// has none (NULL). Layers are drawn bottom first.
typedef struct {
    HWND target;
    Layer *layers;
    int layer_count;
} Page;

// A window on the monitor being swiped. `full` means it fills the screen (maximized or
// fullscreen). `started` is when its app launched.
typedef struct {
    HWND handle;
    bool full;
    bool parked;
    long long started;
    RECT park_window, park_frame;
} WindowInfo;

typedef struct {
    Page *pages;
    int count;
    int current; // the page on screen now, or -1 if there is none
    Layer *layer_storage;
} Strip;

// windows: top of the z-order first. Free the result with strip_free.
void strip_build(Strip *strip, const WindowInfo *windows, int count, bool desktop_page);
void strip_free(Strip *strip);
