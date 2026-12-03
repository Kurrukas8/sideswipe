#include "strip.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Launch order, then window handle, so the order never shuffles.
static int by_launch(const void *a, const void *b)
{
    const WindowInfo *x = *(const WindowInfo *const *)a;
    const WindowInfo *y = *(const WindowInfo *const *)b;
    if (x->started != y->started) return x->started < y->started ? -1 : 1;
    uintptr_t hx = (uintptr_t)x->handle, hy = (uintptr_t)y->handle;
    return hx < hy ? -1 : hx > hy;
}

static Layer plain_layer(HWND window)
{
    Layer layer;
    memset(&layer, 0, sizeof layer);
    layer.window = window;
    return layer;
}

void strip_build(Strip *strip, const WindowInfo *windows, int count, bool desktop_page)
{
    memset(strip, 0, sizeof *strip);
    strip->current = -1;

    // Worst case: every window on the Desktop page, plus one layer per full window, plus the
    // small windows floating over the frontmost full window drawn a second time on its page.
    size_t slots = (size_t)count + 1;
    strip->layer_storage = calloc(slots * 2, sizeof(Layer));
    strip->pages = calloc(slots, sizeof(Page));
    const WindowInfo **small_windows = calloc(slots, sizeof *small_windows); // top of the z-order first
    const WindowInfo **full_windows = calloc(slots, sizeof *full_windows);
    if (!strip->layer_storage || !strip->pages || !small_windows || !full_windows) {
        free(small_windows);
        free(full_windows);
        strip_free(strip);
        return;
    }

    int small_count = 0, full_count = 0;
    int above_top = 0; // how many small windows float over the frontmost full window
    HWND top = NULL;
    for (int i = 0; i < count; i++) {
        const WindowInfo *w = &windows[i];
        if (w->parked) {
            full_windows[full_count++] = w;
        } else if (!w->full) {
            small_windows[small_count++] = w;
        } else {
            if (!top) {
                top = w->handle;
                above_top = small_count;
            }
            full_windows[full_count++] = w;
        }
    }

    // With no screen-filling window showing, what is on screen is the desktop.
    bool on_desktop = top == NULL;
    Layer *next = strip->layer_storage;

    if (desktop_page && (small_count > 0 || on_desktop)) {
        Page *page = &strip->pages[strip->count++];
        page->target = NULL;
        page->layers = next;
        for (int i = small_count - 1; i >= 0; i--) *next++ = plain_layer(small_windows[i]->handle);
        page->layer_count = small_count;
    }

    qsort(full_windows, (size_t)full_count, sizeof *full_windows, by_launch);
    for (int i = 0; i < full_count; i++) {
        const WindowInfo *w = full_windows[i];
        Page *page = &strip->pages[strip->count];
        page->target = w->handle;
        page->layers = next;

        Layer own = plain_layer(w->handle);
        own.parked = w->parked;
        own.park_window = w->park_window;
        own.park_frame = w->park_frame;
        *next++ = own;

        // Draw the page on screen as it really looks, so the swipe starts without a jump.
        if (w->handle == top) {
            for (int k = above_top - 1; k >= 0; k--) *next++ = plain_layer(small_windows[k]->handle);
            strip->current = strip->count;
        }
        page->layer_count = (int)(next - page->layers);
        strip->count++;
    }

    if (on_desktop) strip->current = (strip->count > 0 && strip->pages[0].target == NULL) ? 0 : -1;

    free(small_windows);
    free(full_windows);
}

void strip_free(Strip *strip)
{
    free(strip->pages);
    free(strip->layer_storage);
    memset(strip, 0, sizeof *strip);
    strip->current = -1;
}
