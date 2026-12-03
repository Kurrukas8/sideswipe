#include "nav.h"

#include <math.h>
#include <string.h>

#define MAX_AMOUNT 1.4
#define STALE_AFTER 0.4        // seconds without reports before we give up
#define FALLBACK_PAD_WIDTH 1200

void nav_init(Nav *nav, NavSurface surface)
{
    memset(nav, 0, sizeof *nav);
    nav->surface = surface;
    nav->pad_fraction = NAV_PAD_FRACTION;
}

bool nav_idle(const Nav *nav)
{
    return nav->state == NAV_IDLE;
}

static void finish(Nav *nav, int direction)
{
    bool tracking = nav->state == NAV_TRACKING;
    nav->state = NAV_IDLE;
    nav->amount = 0;
    if (tracking) nav->surface.finish(nav->surface.ctx, direction);
}

void nav_frame(Nav *nav, const Contact *contacts, int count, int pad_width, double now)
{
    nav->last_frame = now;

    if (count > 2) {
        // Three or more fingers is a different gesture. Stay out of the way until they have
        // all lifted, so its fingers landing or leaving one by one can't look like ours.
        nav->blocked = true;
        finish(nav, NAV_NONE);
        return;
    }
    if (count < 2) {
        int direction = nav->amount >= 1 ? NAV_BACK : nav->amount <= -1 ? NAV_FORWARD : NAV_NONE;
        finish(nav, direction);
        if (count == 0) nav->blocked = false;
        return;
    }
    if (nav->blocked) return;

    double cx = (contacts[0].x + contacts[1].x) / 2.0;
    double cy = (contacts[0].y + contacts[1].y) / 2.0;
    double pad = pad_width > 0 ? pad_width : FALLBACK_PAD_WIDTH;

    switch (nav->state) {
    case NAV_IDLE:
        nav->state = NAV_PENDING;
        nav->anchor_x = cx;
        nav->anchor_y = cy;
        break;

    case NAV_PENDING: {
        double dx = fabs(cx - nav->anchor_x), dy = fabs(cy - nav->anchor_y);
        double slop = pad * NAV_SLOP_FRACTION;
        if (dx < slop && dy < slop) break;
        // Ordinary scrolling is mostly up and down; only a clearly sideways pull counts.
        if (dx < dy * NAV_STRAIGHTNESS || !nav->surface.begin(nav->surface.ctx)) {
            nav->state = NAV_IGNORED;
            break;
        }
        nav->state = NAV_TRACKING;
        nav->anchor_x = cx;
        nav->amount = 0;
        nav->surface.progress(nav->surface.ctx, 0);
        break;
    }

    case NAV_TRACKING: {
        double amount = (cx - nav->anchor_x) / (pad * nav->pad_fraction);
        if (amount > MAX_AMOUNT) amount = MAX_AMOUNT;
        if (amount < -MAX_AMOUNT) amount = -MAX_AMOUNT;
        nav->amount = amount;
        nav->surface.progress(nav->surface.ctx, amount);
        break;
    }

    case NAV_IGNORED:
        break;
    }
}

void nav_watchdog(Nav *nav, double now)
{
    if (nav->state == NAV_IDLE || now - nav->last_frame < STALE_AFTER) return;
    finish(nav, NAV_NONE);
    nav->blocked = false;
}
