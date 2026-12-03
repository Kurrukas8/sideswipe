// A borderless, non-activating window that covers the work area for the length of a swipe and
// draws the pages with live DWM thumbnails of their windows, at whatever position it is given.
// The desktop itself is drawn behind them, so smaller windows slide over the wallpaper.
#pragma once
#include <windows.h>

#include "strip.h"

// Draw the desktop behind the sliding windows. Set to 0 for a plain dark backdrop.
#define SHOW_DESKTOP_BACKDROP 1

// `window` is a hidden popup window created by the app for the overlay to draw in.
void overlay_init(HWND window);

// Covers `area` (screen pixels) and prepares to draw the given pages. Nothing is shown until
// the first overlay_render. The strip must stay alive until overlay_dismiss.
void overlay_open(const RECT *area, const Strip *strip);

// Draws the strip at a fractional page position: page floor(position) has slid out to the
// left by the fraction, and the following page is coming in from the right.
void overlay_render(double position);

// Activating another window can put it above us if it is itself always-on-top.
void overlay_stay_on_top(void);

void overlay_dismiss(void);
