// The round arrow that slides in from the edge of a File Explorer window while two fingers
// pull sideways, and the back/forward command sent when they let go.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <windows.h>

#include "nav.h"

// `window` is a hidden layered popup window created by the app for the arrow to draw in.
void badge_init(HWND window);

// The three calls of a NavSurface (see nav.h).
bool badge_begin(void *ctx);
void badge_progress(void *ctx, double amount);
void badge_finish(void *ctx, int direction);

// Draws the arrow into `size` x `size` pixels of premultiplied BGRA. `direction` is NAV_BACK
// or NAV_FORWARD; `armed` is the look once the pull is far enough to navigate.
void badge_draw(uint32_t *pixels, int size, int direction, bool armed);
