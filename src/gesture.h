// Three-finger horizontal swipe, modelled on macOS: the strip of pages follows the fingers
// 1:1 while they are down, and on release it glides to the nearest page (or the next one, on
// a flick). Pure logic with no Windows calls, so it can be tested with synthetic frames.
#pragma once
#include <stdbool.h>

// ---- tuning
#define PAD_FRACTION_PER_PAGE 0.45 // share of the pad's width that moves one full page, at medium sensitivity
#define SLOP_FRACTION         0.015 // movement needed before the gesture picks a direction
#define FLICK_VELOCITY        1.5  // pages/second; a faster release always changes page
#define FLICK_DEAD_ZONE       0.15 // after a full page, a flick needs this much extra travel
#define SPRING_STIFFNESS      22.0 // higher = the release glide settles faster
#define SWIPE_LEFT_IS_NEXT    1    // set to 0 if left and right feel backwards

// Sensitivity levels, as shown in Settings. Each step up needs a little less finger travel;
// the lowest level needs twice the travel of the middle one, and the highest half of it.
#define SENSITIVITY_MIN     1
#define SENSITIVITY_DEFAULT 5
#define SENSITIVITY_MAX     9

// How much less travel a level needs than the middle level: 0.5 at the lowest, 2 at the highest.
double sensitivity_factor(int level);

typedef struct {
    int id, x, y;
} Contact;

// What the gesture drives: a circular strip of pages (see strip.h for what goes on a page).
// A position of 2.25 means page 2 has slid a quarter of the way out and page 3 a quarter in.
// Positions are unbounded; the surface wraps them onto the strip.
typedef struct {
    void *ctx;
    // Snapshot the pages and get ready to draw. False if there is nothing to switch to.
    bool (*begin)(void *ctx, int *count, int *current);
    void (*render)(void *ctx, double position);
    // Make this page the real state of the screen (index already wrapped into 0..count-1).
    void (*commit)(void *ctx, int index);
    void (*end)(void *ctx);
    // Start or stop calling gesture_tick once per display frame.
    void (*animate)(void *ctx, bool on);
} Surface;

typedef enum { G_IDLE, G_PENDING, G_TRACKING, G_IGNORED, G_SETTLING } GestureState;

typedef struct {
    Surface surface;
    double pad_fraction;        // share of the pad's width that moves one full page
    GestureState state;
    int count, active;          // strip size, and the page index that currently has focus
    double anchor_x, anchor_y;  // finger centroid where tracking started
    double base_pos, pos;       // strip position at the anchor, and now
    int origin;                 // page the current drag started from
    double last_frame;

    // release glide: a critically damped spring from (x0, v0) towards target
    int target;
    double x0, v0, t0;

    struct { double t, pos; } samples[32];
    int sample_count;
} Gesture;

void gesture_init(Gesture *g, Surface surface);

// contacts: the fingers touching the pad. pad_width: range of Contact.x (0 if unknown).
// Times are in seconds from any fixed starting point.
void gesture_frame(Gesture *g, const Contact *contacts, int count, int pad_width, double now);

// Call once per display frame while the release glide is running.
void gesture_tick(Gesture *g, double now);

// Call a few times a second while a gesture is in progress: a safety net for touchpads that
// stop reporting without telling us the fingers lifted.
void gesture_watchdog(Gesture *g, double now);

bool gesture_idle(const Gesture *g);

// Where the strip should come to rest after the fingers lift.
int gesture_pick_target(double position, double velocity, int origin);

// Wraps any page number onto 0..n-1.
int wrap_index(long long value, int n);
