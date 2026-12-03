// Two-finger horizontal swipe for going back and forward, as in a browser: pull sideways far
// enough, let go, and it navigates. Let go early, or pull back, and nothing happens.
// Pure logic with no Windows calls, so it can be tested with synthetic frames.
#pragma once
#include <stdbool.h>

#include "gesture.h"

// ---- tuning
#define NAV_PAD_FRACTION  0.13 // share of the pad's width to pull before letting go navigates, at medium sensitivity
#define NAV_SLOP_FRACTION 0.03 // movement needed before the gesture picks a direction
#define NAV_STRAIGHTNESS  2.0  // sideways travel must be this many times the up/down travel

enum { NAV_NONE = 0, NAV_BACK = 1, NAV_FORWARD = -1 };

typedef struct {
    void *ctx;
    // Is there something in front that can go back and forward? Called once per swipe.
    bool (*begin)(void *ctx);
    // How far the fingers have pulled: 0 at rest, +1 far enough to go back (fingers moved
    // right), -1 far enough to go forward. Can pass 1 a little.
    void (*progress)(void *ctx, double amount);
    // The fingers lifted: NAV_BACK, NAV_FORWARD, or NAV_NONE if it didn't go far enough.
    void (*finish)(void *ctx, int direction);
} NavSurface;

typedef enum { NAV_IDLE, NAV_PENDING, NAV_TRACKING, NAV_IGNORED } NavState;

typedef struct {
    NavSurface surface;
    double pad_fraction; // share of the pad's width to pull before letting go navigates
    NavState state;
    double anchor_x, anchor_y;
    double amount;
    bool blocked; // a third finger was involved; wait until every finger has lifted
    double last_frame;
} Nav;

void nav_init(Nav *nav, NavSurface surface);
void nav_frame(Nav *nav, const Contact *contacts, int count, int pad_width, double now);

// Safety net for a touchpad that stops reporting mid-swipe: gives up without navigating.
void nav_watchdog(Nav *nav, double now);

bool nav_idle(const Nav *nav);
