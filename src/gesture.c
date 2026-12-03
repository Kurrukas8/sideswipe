#include "gesture.h"

#include <math.h>
#include <string.h>

#define MAX_VELOCITY      10.0 // pages/second
#define VELOCITY_WINDOW   0.08 // seconds of recent movement used to measure a flick
#define STALE_AFTER       0.4  // seconds without reports before we assume a lift
#define MAX_SETTLE        0.8  // seconds; hard cap on the release glide
#define FALLBACK_PAD_WIDTH 1200 // used when the touchpad doesn't report its range

#define SAMPLE_CAPACITY ((int)(sizeof(((Gesture *)0)->samples) / sizeof(((Gesture *)0)->samples[0])))

void gesture_init(Gesture *g, Surface surface)
{
    memset(g, 0, sizeof *g);
    g->surface = surface;
    g->pad_fraction = PAD_FRACTION_PER_PAGE;
}

double sensitivity_factor(int level)
{
    if (level < SENSITIVITY_MIN) level = SENSITIVITY_MIN;
    if (level > SENSITIVITY_MAX) level = SENSITIVITY_MAX;
    double half_range = (SENSITIVITY_MAX - SENSITIVITY_MIN) / 2.0;
    return pow(2.0, (level - SENSITIVITY_DEFAULT) / half_range);
}

bool gesture_idle(const Gesture *g)
{
    return g->state == G_IDLE;
}

int wrap_index(long long value, int n)
{
    return (int)((value % n + n) % n);
}

int gesture_pick_target(double position, double velocity, int origin)
{
    if (fabs(velocity) < FLICK_VELOCITY) return (int)round(position);

    // A flick always moves on from the starting page. Once a full page has gone by, it has
    // to carry a little further, so an energetic one-page swipe doesn't skip two.
    double dead = fabs(position - origin) < 1 ? 0 : FLICK_DEAD_ZONE;
    return velocity > 0 ? (int)ceil(position - dead) : (int)floor(position + dead);
}

static void add_sample(Gesture *g, double t, double pos)
{
    if (g->sample_count == SAMPLE_CAPACITY) {
        memmove(&g->samples[0], &g->samples[1], sizeof g->samples[0] * (SAMPLE_CAPACITY - 1));
        g->sample_count--;
    }
    g->samples[g->sample_count].t = t;
    g->samples[g->sample_count].pos = pos;
    g->sample_count++;
}

// Pages/second over the last few reports before the lift. Zero if the fingers had stopped.
static double velocity(const Gesture *g, double now)
{
    if (g->sample_count < 2) return 0;
    double last_t = g->samples[g->sample_count - 1].t;
    double last_pos = g->samples[g->sample_count - 1].pos;
    if (now - last_t > VELOCITY_WINDOW) return 0;

    double first_t = last_t, first_pos = last_pos;
    for (int i = g->sample_count - 2; i >= 0 && last_t - g->samples[i].t <= VELOCITY_WINDOW; i--) {
        first_t = g->samples[i].t;
        first_pos = g->samples[i].pos;
    }

    double dt = last_t - first_t;
    return dt < 0.004 ? 0 : (last_pos - first_pos) / dt;
}

// Advances the spring to `now`. Returns true once the time cap is reached.
static bool glide(Gesture *g, double now, double *speed)
{
    double t = now - g->t0;
    if (t < 0) t = 0;
    double w = SPRING_STIFFNESS;
    double k = g->v0 + w * g->x0;
    double e = exp(-w * t);
    g->pos = g->target + (g->x0 + k * t) * e;
    *speed = (g->v0 - w * k * t) * e;
    return t >= MAX_SETTLE;
}

static void start_tracking(Gesture *g, double cx, double position, double now)
{
    g->state = G_TRACKING;
    g->anchor_x = cx;
    g->base_pos = g->pos = position;
    g->origin = (int)round(position);
    g->sample_count = 0;
    add_sample(g, now, g->pos);
}

static void release(Gesture *g, double now)
{
    double v = velocity(g, now);
    if (v > MAX_VELOCITY) v = MAX_VELOCITY;
    if (v < -MAX_VELOCITY) v = -MAX_VELOCITY;

    g->target = gesture_pick_target(g->pos, v, g->origin);
    g->x0 = g->pos - g->target;
    g->v0 = v;
    g->t0 = now;
    g->state = G_SETTLING;

    // Switch focus now, underneath the overlay, so the real window is ready and already
    // receiving keys by the time the glide ends.
    int index = wrap_index(g->target, g->count);
    if (index != g->active) {
        g->active = index;
        g->surface.commit(g->surface.ctx, index);
    }
    g->surface.animate(g->surface.ctx, true);
}

void gesture_frame(Gesture *g, const Contact *contacts, int count, int pad_width, double now)
{
    g->last_frame = now;

    if (count != 3) {
        if (g->state == G_TRACKING) release(g, now);
        else if (g->state == G_PENDING) g->state = G_IDLE;
        else if (g->state == G_IGNORED && count == 0) g->state = G_IDLE;
        return;
    }

    double cx = (contacts[0].x + contacts[1].x + contacts[2].x) / 3.0;
    double cy = (contacts[0].y + contacts[1].y + contacts[2].y) / 3.0;
    double pad = pad_width > 0 ? pad_width : FALLBACK_PAD_WIDTH;

    switch (g->state) {
    case G_IDLE:
        g->state = G_PENDING;
        g->anchor_x = cx;
        g->anchor_y = cy;
        break;

    case G_PENDING: {
        double dx = cx - g->anchor_x, dy = cy - g->anchor_y;
        double slop = pad * SLOP_FRACTION;
        if (fabs(dx) < slop && fabs(dy) < slop) break;
        if (fabs(dy) > fabs(dx) ||
            !g->surface.begin(g->surface.ctx, &g->count, &g->active) || g->count < 2) {
            g->state = G_IGNORED; // vertical swipe, or nothing to switch to
            break;
        }
        start_tracking(g, cx, g->active, now);
        g->surface.render(g->surface.ctx, g->pos);
        break;
    }

    case G_SETTLING: {
        // Fingers came back down mid-glide: grab the strip where it is.
        double speed;
        glide(g, now, &speed);
        g->surface.animate(g->surface.ctx, false);
        start_tracking(g, cx, g->pos, now);
        break;
    }

    case G_TRACKING: {
        double travel = (g->anchor_x - cx) / (pad * g->pad_fraction);
        g->pos = g->base_pos + (SWIPE_LEFT_IS_NEXT ? travel : -travel);
        add_sample(g, now, g->pos);
        g->surface.render(g->surface.ctx, g->pos);
        break;
    }

    case G_IGNORED:
        break;
    }
}

void gesture_tick(Gesture *g, double now)
{
    if (g->state != G_SETTLING) return;

    double speed;
    bool done = glide(g, now, &speed);
    if (done || (fabs(g->pos - g->target) < 0.0005 && fabs(speed) < 0.02)) {
        g->pos = g->target;
        g->surface.render(g->surface.ctx, g->pos);
        g->surface.animate(g->surface.ctx, false);
        g->surface.end(g->surface.ctx);
        g->state = G_IDLE;
        return;
    }
    g->surface.render(g->surface.ctx, g->pos);
}

void gesture_watchdog(Gesture *g, double now)
{
    // The glide should have ended by itself; if its clock stalled, finish it here.
    if (g->state == G_SETTLING && now - g->t0 > MAX_SETTLE + 0.2) gesture_tick(g, now);

    if (now - g->last_frame < STALE_AFTER) return;
    if (g->state == G_TRACKING) release(g, now);
    else if (g->state == G_PENDING || g->state == G_IGNORED) g->state = G_IDLE;
}
