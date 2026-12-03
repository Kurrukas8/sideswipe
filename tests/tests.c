// Tests for the logic that needs no real touchpad or windows: the three-finger swipe, the
// grouping of windows into pages, and the two-finger back/forward pull. Built and run by
// build.ps1.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "gesture.h"
#include "nav.h"
#include "strip.h"

// ---- a very small test framework

static int checks, failures;
static const char *current_test;

#define CHECK(condition)                                                                  \
    do {                                                                                  \
        checks++;                                                                         \
        if (!(condition)) {                                                               \
            failures++;                                                                   \
            printf("FAIL %s (line %d): %s\n", current_test, __LINE__, #condition);        \
        }                                                                                 \
    } while (0)

#define CHECK_NEAR(actual, expected, tolerance) CHECK(fabs((double)(actual) - (double)(expected)) <= (tolerance))
#define RUN(test)                                                                         \
    do {                                                                                  \
        current_test = #test;                                                             \
        test();                                                                           \
    } while (0)

// ---- gesture: a fake surface that records what the gesture asks for

#define PAD 1000 // touchpad width in device units
#define FRAME_TIME (1.0 / 125.0)

typedef struct {
    Gesture gesture;
    int count, current; // what the surface reports at begin
    int begins, ends;
    double renders[8192];
    int render_count;
    int commits[16];
    int commit_count;
    bool animating;
    double time;
} Rig;

static bool rig_begin(void *ctx, int *count, int *current)
{
    Rig *rig = ctx;
    rig->begins++;
    *count = rig->count;
    *current = rig->current;
    return rig->count >= 2;
}

static void rig_render(void *ctx, double position)
{
    Rig *rig = ctx;
    if (rig->render_count < 8192) rig->renders[rig->render_count++] = position;
}

static void rig_commit(void *ctx, int index)
{
    Rig *rig = ctx;
    if (rig->commit_count < 16) rig->commits[rig->commit_count++] = index;
}

static void rig_end(void *ctx)
{
    ((Rig *)ctx)->ends++;
}

static void rig_animate(void *ctx, bool on)
{
    ((Rig *)ctx)->animating = on;
}

static void rig_init(Rig *rig)
{
    memset(rig, 0, sizeof *rig);
    rig->count = 3;
    Surface surface = {rig, rig_begin, rig_render, rig_commit, rig_end, rig_animate};
    gesture_init(&rig->gesture, surface);
}

static double last_render(const Rig *rig)
{
    return rig->render_count > 0 ? rig->renders[rig->render_count - 1] : NAN;
}

static void touch_with(Rig *rig, double x, double y, int fingers)
{
    Contact contacts[5];
    for (int i = 0; i < fingers; i++) {
        contacts[i].id = i;
        contacts[i].x = (int)x + (i - 1) * 120;
        contacts[i].y = (int)y + i * 10;
    }
    rig->time += FRAME_TIME;
    gesture_frame(&rig->gesture, contacts, fingers, PAD, rig->time);
}

static void touch(Rig *rig, double x)
{
    touch_with(rig, x, 300, 3);
}

// Moves three fingers in a straight line, one report per touchpad frame.
static void drag_xy(Rig *rig, double from_x, double to_x, double from_y, double to_y, double seconds)
{
    int frames = (int)round(seconds / FRAME_TIME);
    if (frames < 2) frames = 2;
    for (int i = 0; i <= frames; i++) {
        double f = i / (double)frames;
        touch_with(rig, from_x + (to_x - from_x) * f, from_y + (to_y - from_y) * f, 3);
    }
}

static void drag(Rig *rig, double from_x, double to_x, double seconds)
{
    drag_xy(rig, from_x, to_x, 300, 300, seconds);
}

static void hold(Rig *rig, double x, double seconds)
{
    for (double t = 0; t < seconds; t += FRAME_TIME) touch(rig, x);
}

static void lift(Rig *rig)
{
    rig->time += FRAME_TIME;
    gesture_frame(&rig->gesture, NULL, 0, PAD, rig->time);
}

// Runs display frames until the release glide finishes.
static void settle(Rig *rig)
{
    for (int i = 0; i < 600 && rig->animating; i++) {
        rig->time += 1.0 / 60.0;
        gesture_tick(&rig->gesture, rig->time);
    }
}

static void pick_target_chooses_resting_page(void)
{
    CHECK(gesture_pick_target(0.30, 0.0, 0) == 0);    // slow, under halfway: back where it started
    CHECK(gesture_pick_target(0.60, 0.0, 0) == 1);    // slow, past halfway: next page
    CHECK(gesture_pick_target(0.05, 3.0, 0) == 1);    // short flick forward: next page
    CHECK(gesture_pick_target(-0.05, -3.0, 0) == -1); // short flick backward: previous page
    CHECK(gesture_pick_target(0.60, -3.0, 0) == 0);   // dragged forward, flicked back: cancel
    CHECK(gesture_pick_target(1.02, 3.0, 0) == 1);    // energetic one-page swipe doesn't skip to page 2
    CHECK(gesture_pick_target(1.30, 3.0, 0) == 2);    // clearly into the second page: carry on to it
    CHECK(gesture_pick_target(2.40, 0.0, 0) == 2);    // long slow drag: nearest page
}

static void strip_follows_the_fingers_while_they_are_down(void)
{
    static Rig rig;
    rig_init(&rig);
    drag(&rig, 800, 500, 1.0);

    CHECK(rig.begins == 1);
    CHECK(rig.commit_count == 0); // nothing switches until release
    CHECK(rig.render_count > 50);
    CHECK_NEAR(rig.renders[0], 0, 0.001);
    for (int i = 1; i < rig.render_count; i++) CHECK(rig.renders[i] >= rig.renders[i - 1]);

    // 300 units of travel, less the slop, at 450 units per page.
    CHECK(last_render(&rig) >= 0.60 && last_render(&rig) <= 0.67);
}

static void slow_drag_past_halfway_switches_to_the_next_window(void)
{
    static Rig rig;
    rig_init(&rig);
    drag(&rig, 800, 500, 1.0);
    hold(&rig, 500, 0.15);
    lift(&rig);

    CHECK(rig.commit_count == 1 && rig.commits[0] == 1); // focus moves at release, before the glide
    CHECK(rig.animating);
    settle(&rig);

    CHECK(!rig.animating);
    CHECK(rig.ends == 1);
    CHECK_NEAR(last_render(&rig), 1.0, 1e-6);
    CHECK(gesture_idle(&rig.gesture));
}

static void slow_short_drag_snaps_back_without_switching(void)
{
    static Rig rig;
    rig_init(&rig);
    drag(&rig, 800, 700, 0.8);
    hold(&rig, 700, 0.15);
    lift(&rig);
    settle(&rig);

    CHECK(rig.commit_count == 0);
    CHECK(rig.ends == 1);
    CHECK_NEAR(last_render(&rig), 0.0, 1e-6);
}

static void quick_flick_switches_even_when_short(void)
{
    static Rig rig;
    rig_init(&rig);
    drag(&rig, 800, 720, 0.05);
    lift(&rig);
    settle(&rig);

    CHECK(rig.commit_count == 1 && rig.commits[0] == 1);
    CHECK_NEAR(last_render(&rig), 1.0, 1e-6);
}

static void swiping_right_goes_to_the_previous_window_and_wraps(void)
{
    static Rig rig;
    rig_init(&rig);
    drag(&rig, 300, 600, 1.0);
    hold(&rig, 600, 0.15);
    lift(&rig);
    settle(&rig);

    CHECK(rig.commit_count == 1 && rig.commits[0] == 2); // from the first of three to the last
    CHECK_NEAR(last_render(&rig), -1.0, 1e-6);
}

static void swiping_past_the_last_window_wraps_to_the_first(void)
{
    static Rig rig;
    rig_init(&rig);
    rig.current = 2;
    drag(&rig, 800, 500, 1.0);
    hold(&rig, 500, 0.15);
    lift(&rig);
    settle(&rig);

    CHECK(rig.commit_count == 1 && rig.commits[0] == 0);
}

static void long_drag_can_cross_several_windows(void)
{
    static Rig rig;
    rig_init(&rig);
    drag(&rig, 950, 50, 1.5); // 900 units is about two pages
    hold(&rig, 50, 0.15);
    lift(&rig);
    settle(&rig);

    CHECK(rig.commit_count == 1 && rig.commits[0] == 2);
    CHECK_NEAR(last_render(&rig), 2.0, 1e-6);
}

static void glide_moves_steadily_towards_the_target(void)
{
    static Rig rig;
    rig_init(&rig);
    drag(&rig, 800, 500, 1.0);
    hold(&rig, 500, 0.15);
    lift(&rig);
    int before = rig.render_count;
    settle(&rig);

    int frames = rig.render_count - before;
    CHECK(frames >= 8 && frames <= 49); // done within 0.8 s at 60 Hz
    for (int i = before + 1; i < rig.render_count; i++) {
        CHECK(rig.renders[i] >= rig.renders[i - 1] - 1e-9);
        CHECK(rig.renders[i] <= 1.0 + 1e-9); // no overshoot from a standing start
    }
}

static void vertical_swipe_is_ignored(void)
{
    static Rig rig;
    rig_init(&rig);
    drag_xy(&rig, 500, 520, 200, 500, 0.5);
    lift(&rig);

    CHECK(rig.begins == 0);
    CHECK(rig.render_count == 0);
    CHECK(gesture_idle(&rig.gesture));
}

static void horizontal_move_after_a_vertical_start_stays_ignored_until_fingers_lift(void)
{
    static Rig rig;
    rig_init(&rig);
    drag_xy(&rig, 500, 500, 200, 400, 0.3);
    drag_xy(&rig, 500, 100, 400, 400, 0.5);
    CHECK(rig.begins == 0);

    lift(&rig);
    drag(&rig, 800, 500, 1.0);
    CHECK(rig.begins == 1);
}

static void other_finger_counts_do_nothing(void)
{
    for (int fingers = 2; fingers <= 4; fingers += 2) {
        static Rig rig;
        rig_init(&rig);
        for (int i = 0; i < 60; i++) touch_with(&rig, 800 - i * 5, 300, fingers);
        lift(&rig);

        CHECK(rig.begins == 0);
        CHECK(gesture_idle(&rig.gesture));
    }
}

static void single_window_is_left_alone(void)
{
    static Rig rig;
    rig_init(&rig);
    rig.count = 1;
    drag(&rig, 800, 500, 0.5);
    lift(&rig);

    CHECK(rig.render_count == 0);
    CHECK(rig.commit_count == 0);
    CHECK(rig.ends == 0);
    CHECK(gesture_idle(&rig.gesture));
}

static void fingers_can_grab_the_strip_mid_glide_and_reverse(void)
{
    static Rig rig;
    rig_init(&rig);
    drag(&rig, 800, 500, 1.0);
    hold(&rig, 500, 0.15);
    lift(&rig);
    CHECK(rig.commit_count == 1 && rig.commits[0] == 1);

    // Two display frames into the glide, the fingers come back and drag the other way.
    rig.time += 1.0 / 60.0;
    gesture_tick(&rig.gesture, rig.time);
    rig.time += 1.0 / 60.0;
    gesture_tick(&rig.gesture, rig.time);
    double grabbed_at = last_render(&rig);
    CHECK(grabbed_at >= 0.63 && grabbed_at <= 0.99);

    touch(&rig, 500);
    CHECK(!rig.animating);
    drag(&rig, 500, 850, 1.0);
    CHECK(last_render(&rig) >= grabbed_at - 0.80 && last_render(&rig) <= grabbed_at - 0.75); // no jump at the grab
    hold(&rig, 850, 0.15);
    lift(&rig);
    settle(&rig);

    CHECK(rig.commit_count == 2 && rig.commits[0] == 1 && rig.commits[1] == 0);
    CHECK(rig.begins == 1); // same strip, not a new snapshot
    CHECK(rig.ends == 1);
    CHECK_NEAR(last_render(&rig), 0.0, 1e-6);
}

static void watchdog_releases_when_the_touchpad_goes_silent(void)
{
    static Rig rig;
    rig_init(&rig);
    drag(&rig, 800, 500, 1.0);

    gesture_watchdog(&rig.gesture, rig.time + 0.1);
    CHECK(!rig.animating); // fingers resting, still down

    rig.time += 0.5;
    gesture_watchdog(&rig.gesture, rig.time);
    CHECK(rig.animating);
    settle(&rig);

    CHECK(rig.commit_count == 1 && rig.commits[0] == 1);
    CHECK(rig.ends == 1);
}

// ---- strip: windows are listed top of the z-order first, as Windows enumerates them

static HWND handle(int id)
{
    return (HWND)(intptr_t)id;
}

static WindowInfo full_window(int id, long long started)
{
    WindowInfo w;
    memset(&w, 0, sizeof w);
    w.handle = handle(id);
    w.full = true;
    w.started = started;
    return w;
}

static WindowInfo small_window(int id)
{
    WindowInfo w;
    memset(&w, 0, sizeof w);
    w.handle = handle(id);
    return w;
}

static WindowInfo parked_window(int id, long long started)
{
    WindowInfo w = full_window(id, started);
    w.parked = true;
    SetRect(&w.park_window, -8, -8, 1928, 1040);
    SetRect(&w.park_frame, 0, 0, 1920, 1032);
    return w;
}

static bool targets_are(const Strip *strip, const int *expected, int n)
{
    if (strip->count != n) return false;
    for (int i = 0; i < n; i++)
        if (strip->pages[i].target != handle(expected[i])) return false;
    return true;
}

static bool layers_are(const Page *page, const int *expected, int n)
{
    if (page->layer_count != n) return false;
    for (int i = 0; i < n; i++)
        if (page->layers[i].window != handle(expected[i])) return false;
    return true;
}

#define TARGETS(strip, ...) targets_are(strip, (const int[]){__VA_ARGS__}, (int)(sizeof((const int[]){__VA_ARGS__}) / sizeof(int)))
#define LAYERS(page, ...) layers_are(page, (const int[]){__VA_ARGS__}, (int)(sizeof((const int[]){__VA_ARGS__}) / sizeof(int)))

static void small_windows_share_one_desktop_page_and_each_full_window_gets_its_own(void)
{
    WindowInfo windows[] = {full_window(10, 300), small_window(1), small_window(2), full_window(11, 100), small_window(3), full_window(12, 200)};
    Strip strip;
    strip_build(&strip, windows, 6, true);

    CHECK(TARGETS(&strip, 0, 11, 12, 10));     // desktop first, then by launch time
    CHECK(LAYERS(&strip.pages[0], 3, 2, 1));   // bottom of the z-order first
    CHECK(LAYERS(&strip.pages[1], 11));
    CHECK(strip.current == 3);                 // the frontmost full window
    strip_free(&strip);
}

static void ten_small_windows_do_not_add_ten_pages(void)
{
    WindowInfo windows[12];
    windows[0] = full_window(100, 1);
    windows[1] = full_window(101, 2);
    for (int i = 1; i <= 10; i++) windows[i + 1] = small_window(i);
    Strip strip;
    strip_build(&strip, windows, 12, true);

    CHECK(strip.count == 3);
    CHECK(strip.pages[0].layer_count == 10);
    strip_free(&strip);
}

static void small_windows_floating_over_the_current_full_window_are_drawn_with_it(void)
{
    WindowInfo windows[] = {small_window(1), small_window(2), full_window(10, 100), small_window(3), full_window(11, 200)};
    Strip strip;
    strip_build(&strip, windows, 5, true);

    CHECK(strip.current == 1);
    CHECK(LAYERS(&strip.pages[1], 10, 2, 1)); // window, then what sits on top of it
    CHECK(LAYERS(&strip.pages[2], 11));       // other pages show just their window
    CHECK(LAYERS(&strip.pages[0], 3, 2, 1));
    strip_free(&strip);
}

static void with_no_full_window_showing_the_desktop_is_the_current_page(void)
{
    WindowInfo windows[] = {small_window(1), small_window(2), parked_window(10, 100), parked_window(11, 200)};
    Strip strip;
    strip_build(&strip, windows, 4, true);

    CHECK(TARGETS(&strip, 0, 10, 11));
    CHECK(strip.current == 0);
    CHECK(strip.pages[1].layers[0].parked); // drawn where it will be when it comes back
    CHECK(strip.pages[1].layers[0].park_frame.right == 1920);
    strip_free(&strip);
}

static void an_empty_desktop_is_still_a_page_while_you_are_on_it(void)
{
    WindowInfo windows[] = {parked_window(10, 100), parked_window(11, 200)};
    Strip strip;
    strip_build(&strip, windows, 2, true);

    CHECK(TARGETS(&strip, 0, 10, 11));
    CHECK(strip.pages[0].layer_count == 0);
    CHECK(strip.current == 0);
    strip_free(&strip);
}

static void an_empty_desktop_is_left_out_when_a_full_window_is_showing(void)
{
    WindowInfo windows[] = {full_window(10, 100), full_window(11, 200), parked_window(12, 50)};
    Strip strip;
    strip_build(&strip, windows, 3, true);

    CHECK(TARGETS(&strip, 12, 10, 11));
    CHECK(strip.current == 1);
    strip_free(&strip);
}

static void parked_windows_keep_their_place_in_launch_order(void)
{
    WindowInfo windows[] = {full_window(11, 200), small_window(1), parked_window(10, 100), parked_window(12, 300)};
    Strip strip;
    strip_build(&strip, windows, 4, true);

    CHECK(TARGETS(&strip, 0, 10, 11, 12));
    CHECK(strip.current == 2);
    strip_free(&strip);
}

static void without_the_desktop_page_only_full_windows_take_part(void)
{
    WindowInfo windows[] = {small_window(1), full_window(10, 100), small_window(2), full_window(11, 200)};
    Strip strip;
    strip_build(&strip, windows, 4, false);

    CHECK(TARGETS(&strip, 10, 11));
    CHECK(strip.current == 0);
    strip_free(&strip);
}

static void without_the_desktop_page_there_is_nowhere_to_start_from_on_the_desktop(void)
{
    WindowInfo windows[] = {small_window(1), small_window(2)};
    Strip strip;
    strip_build(&strip, windows, 2, false);

    CHECK(strip.current == -1);
    strip_free(&strip);
}

static void no_windows_at_all_is_handled(void)
{
    Strip strip;
    strip_build(&strip, NULL, 0, true);

    CHECK(strip.count == 1);                 // just the empty desktop
    CHECK(strip.pages[0].target == NULL);
    CHECK(strip.current == 0);
    strip_free(&strip);
}


// ---- nav: two-finger back and forward

typedef struct {
    Nav nav;
    bool available; // whether there is a folder window in front
    int begins, finishes;
    int result;     // direction of the last finish
    double amounts[4096];
    int amount_count;
    double time;
} NavRig;

static bool nav_rig_begin(void *ctx)
{
    NavRig *rig = ctx;
    rig->begins++;
    return rig->available;
}

static void nav_rig_progress(void *ctx, double amount)
{
    NavRig *rig = ctx;
    if (rig->amount_count < 4096) rig->amounts[rig->amount_count++] = amount;
}

static void nav_rig_finish(void *ctx, int direction)
{
    NavRig *rig = ctx;
    rig->finishes++;
    rig->result = direction;
}

static void nav_rig_init(NavRig *rig)
{
    memset(rig, 0, sizeof *rig);
    rig->available = true;
    rig->result = 99;
    NavSurface surface = {rig, nav_rig_begin, nav_rig_progress, nav_rig_finish};
    nav_init(&rig->nav, surface);
}

static void nav_touch(NavRig *rig, double x, double y, int fingers)
{
    Contact contacts[5];
    for (int i = 0; i < fingers; i++) {
        contacts[i].id = i;
        contacts[i].x = (int)x + i * 130;
        contacts[i].y = (int)y + i * 15;
    }
    rig->time += FRAME_TIME;
    nav_frame(&rig->nav, contacts, fingers, PAD, rig->time);
}

static void nav_drag(NavRig *rig, double from_x, double to_x, double from_y, double to_y, double seconds)
{
    int frames = (int)round(seconds / FRAME_TIME);
    for (int i = 0; i <= frames; i++) {
        double f = i / (double)frames;
        nav_touch(rig, from_x + (to_x - from_x) * f, from_y + (to_y - from_y) * f, 2);
    }
}

static void nav_lift(NavRig *rig)
{
    nav_touch(rig, 0, 0, 0);
}

static void pulling_right_and_letting_go_goes_back(void)
{
    static NavRig rig;
    nav_rig_init(&rig);
    nav_drag(&rig, 300, 600, 300, 300, 0.4); // 300 units; 130 are needed
    CHECK(rig.begins == 1);
    CHECK(rig.finishes == 0); // nothing happens until the fingers lift
    CHECK(rig.amount_count > 10);
    CHECK_NEAR(rig.amounts[0], 0, 1e-9);
    for (int i = 1; i < rig.amount_count; i++) CHECK(rig.amounts[i] >= rig.amounts[i - 1]);
    CHECK(rig.amounts[rig.amount_count - 1] >= 1);

    nav_lift(&rig);
    CHECK(rig.finishes == 1 && rig.result == NAV_BACK);
    CHECK(nav_idle(&rig.nav));
}

static void pulling_left_and_letting_go_goes_forward(void)
{
    static NavRig rig;
    nav_rig_init(&rig);
    nav_drag(&rig, 600, 300, 300, 300, 0.4);
    nav_lift(&rig);
    CHECK(rig.finishes == 1 && rig.result == NAV_FORWARD);
}

static void a_short_pull_does_nothing(void)
{
    static NavRig rig;
    nav_rig_init(&rig);
    nav_drag(&rig, 300, 400, 300, 300, 0.3); // 100 units, less the slop: not far enough
    nav_lift(&rig);
    CHECK(rig.finishes == 1 && rig.result == NAV_NONE);
}

static void pulling_back_before_letting_go_cancels(void)
{
    static NavRig rig;
    nav_rig_init(&rig);
    nav_drag(&rig, 300, 650, 300, 300, 0.4);
    nav_drag(&rig, 650, 350, 300, 300, 0.4);
    nav_lift(&rig);
    CHECK(rig.finishes == 1 && rig.result == NAV_NONE);
}

static void lifting_one_finger_first_still_counts(void)
{
    static NavRig rig;
    nav_rig_init(&rig);
    nav_drag(&rig, 300, 600, 300, 300, 0.4);
    nav_touch(&rig, 600, 300, 1);
    CHECK(rig.finishes == 1 && rig.result == NAV_BACK);
    nav_lift(&rig);
    CHECK(rig.finishes == 1); // and only once
}

static void scrolling_up_and_down_is_left_alone(void)
{
    static NavRig rig;
    nav_rig_init(&rig);
    nav_drag(&rig, 500, 530, 200, 600, 0.5);
    nav_drag(&rig, 530, 900, 600, 600, 0.5); // turning sideways later doesn't change that
    nav_lift(&rig);
    CHECK(rig.begins == 0);
    CHECK(rig.finishes == 0);
    CHECK(nav_idle(&rig.nav));
}

static void a_diagonal_scroll_is_left_alone(void)
{
    static NavRig rig;
    nav_rig_init(&rig);
    nav_drag(&rig, 300, 600, 300, 520, 0.4); // sideways, but not clearly so
    nav_lift(&rig);
    CHECK(rig.begins == 0);
    CHECK(rig.finishes == 0);
}

static void nothing_happens_without_a_folder_in_front(void)
{
    static NavRig rig;
    nav_rig_init(&rig);
    rig.available = false;
    nav_drag(&rig, 300, 700, 300, 300, 0.4);
    nav_lift(&rig);
    CHECK(rig.begins == 1); // asked once, not on every report
    CHECK(rig.amount_count == 0);
    CHECK(rig.finishes == 0);
}

static void a_three_finger_swipe_is_never_mistaken_for_two(void)
{
    static NavRig rig;
    nav_rig_init(&rig);
    // Fingers land one after another, swipe as three, then leave one after another.
    nav_touch(&rig, 300, 300, 1);
    nav_touch(&rig, 300, 300, 2);
    for (int i = 0; i < 40; i++) nav_touch(&rig, 300 + i * 10, 300, 3);
    for (int i = 0; i < 40; i++) nav_touch(&rig, 700 + i * 10, 300, 2); // one finger up, two still sliding
    nav_touch(&rig, 1100, 300, 1);
    nav_lift(&rig);
    CHECK(rig.begins == 0);
    CHECK(rig.finishes == 0);

    // Afterwards, two fingers work again.
    nav_drag(&rig, 300, 600, 300, 300, 0.4);
    nav_lift(&rig);
    CHECK(rig.finishes == 1 && rig.result == NAV_BACK);
}

static void a_third_finger_joining_cancels_the_pull(void)
{
    static NavRig rig;
    nav_rig_init(&rig);
    nav_drag(&rig, 300, 600, 300, 300, 0.4);
    nav_touch(&rig, 600, 300, 3);
    CHECK(rig.finishes == 1 && rig.result == NAV_NONE);
}

static void nav_watchdog_gives_up_without_navigating(void)
{
    static NavRig rig;
    nav_rig_init(&rig);
    nav_drag(&rig, 300, 600, 300, 300, 0.4);
    nav_watchdog(&rig.nav, rig.time + 0.1);
    CHECK(rig.finishes == 0);
    nav_watchdog(&rig.nav, rig.time + 0.5);
    CHECK(rig.finishes == 1 && rig.result == NAV_NONE);
    CHECK(nav_idle(&rig.nav));
}

// ---- sensitivity

static void sensitivity_levels_span_half_to_double(void)
{
    CHECK_NEAR(sensitivity_factor(SENSITIVITY_MIN), 0.5, 1e-9);
    CHECK_NEAR(sensitivity_factor(SENSITIVITY_DEFAULT), 1.0, 1e-9);
    CHECK_NEAR(sensitivity_factor(SENSITIVITY_MAX), 2.0, 1e-9);
    for (int level = SENSITIVITY_MIN + 1; level <= SENSITIVITY_MAX; level++)
        CHECK(sensitivity_factor(level) > sensitivity_factor(level - 1));
    CHECK_NEAR(sensitivity_factor(-3), 0.5, 1e-9);  // out-of-range values are pulled back in
    CHECK_NEAR(sensitivity_factor(40), 2.0, 1e-9);
}

static void higher_switch_sensitivity_moves_the_strip_further(void)
{
    static Rig normal, sensitive;
    rig_init(&normal);
    rig_init(&sensitive);
    sensitive.gesture.pad_fraction = PAD_FRACTION_PER_PAGE / sensitivity_factor(SENSITIVITY_MAX);
    drag(&normal, 800, 650, 0.6);
    drag(&sensitive, 800, 650, 0.6);

    CHECK_NEAR(last_render(&sensitive), last_render(&normal) * 2, 1e-6);
}

static void lower_folder_sensitivity_needs_a_longer_pull(void)
{
    static NavRig rig;
    nav_rig_init(&rig);
    rig.nav.pad_fraction = NAV_PAD_FRACTION / sensitivity_factor(SENSITIVITY_MIN); // 260 units instead of 130
    nav_drag(&rig, 300, 520, 300, 300, 0.4); // 220 units: enough at medium, not at low
    nav_lift(&rig);
    CHECK(rig.finishes == 1 && rig.result == NAV_NONE);

    nav_drag(&rig, 300, 620, 300, 300, 0.4);
    nav_lift(&rig);
    CHECK(rig.finishes == 2 && rig.result == NAV_BACK);
}

int main(void)
{
    RUN(pick_target_chooses_resting_page);
    RUN(strip_follows_the_fingers_while_they_are_down);
    RUN(slow_drag_past_halfway_switches_to_the_next_window);
    RUN(slow_short_drag_snaps_back_without_switching);
    RUN(quick_flick_switches_even_when_short);
    RUN(swiping_right_goes_to_the_previous_window_and_wraps);
    RUN(swiping_past_the_last_window_wraps_to_the_first);
    RUN(long_drag_can_cross_several_windows);
    RUN(glide_moves_steadily_towards_the_target);
    RUN(vertical_swipe_is_ignored);
    RUN(horizontal_move_after_a_vertical_start_stays_ignored_until_fingers_lift);
    RUN(other_finger_counts_do_nothing);
    RUN(single_window_is_left_alone);
    RUN(fingers_can_grab_the_strip_mid_glide_and_reverse);
    RUN(watchdog_releases_when_the_touchpad_goes_silent);

    RUN(small_windows_share_one_desktop_page_and_each_full_window_gets_its_own);
    RUN(ten_small_windows_do_not_add_ten_pages);
    RUN(small_windows_floating_over_the_current_full_window_are_drawn_with_it);
    RUN(with_no_full_window_showing_the_desktop_is_the_current_page);
    RUN(an_empty_desktop_is_still_a_page_while_you_are_on_it);
    RUN(an_empty_desktop_is_left_out_when_a_full_window_is_showing);
    RUN(parked_windows_keep_their_place_in_launch_order);
    RUN(without_the_desktop_page_only_full_windows_take_part);
    RUN(without_the_desktop_page_there_is_nowhere_to_start_from_on_the_desktop);
    RUN(no_windows_at_all_is_handled);

    RUN(pulling_right_and_letting_go_goes_back);
    RUN(pulling_left_and_letting_go_goes_forward);
    RUN(a_short_pull_does_nothing);
    RUN(pulling_back_before_letting_go_cancels);
    RUN(lifting_one_finger_first_still_counts);
    RUN(scrolling_up_and_down_is_left_alone);
    RUN(a_diagonal_scroll_is_left_alone);
    RUN(nothing_happens_without_a_folder_in_front);
    RUN(a_three_finger_swipe_is_never_mistaken_for_two);
    RUN(a_third_finger_joining_cancels_the_pull);
    RUN(nav_watchdog_gives_up_without_navigating);

    RUN(sensitivity_levels_span_half_to_double);
    RUN(higher_switch_sensitivity_moves_the_strip_further);
    RUN(lower_folder_sensitivity_needs_a_longer_pull);

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
