#include "overlay.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <dwmapi.h>

#include "gesture.h"

// The thumbnails of one page, registered the first time the page comes into view.
typedef struct {
    bool registered;
    HTHUMBNAIL *thumbs; // NULL entries could not be registered
    RECT *rects;        // relative to the overlay
} Drawn;

static HWND overlay;
static const Strip *strip;
static Drawn *drawn;
static RECT area;
static HTHUMBNAIL backdrop[2];
static int backdrop_count;
static int shown_a = -1, shown_b = -1;
static bool open, showing;

void overlay_init(HWND window)
{
    overlay = window;
}

static bool same_size(const RECT *r, const SIZE *size)
{
    return r->right - r->left == size->cx && r->bottom - r->top == size->cy;
}

// Each thumbnail is drawn exactly where its window really is (or will be, for a parked one),
// so hiding the overlay at the end of a swipe reveals an identical picture.
static HTHUMBNAIL register_layer(const Layer *layer, RECT *rect)
{
    RECT window, frame;
    if (layer->parked) {
        window = layer->park_window;
        frame = layer->park_frame;
    } else {
        if (!GetWindowRect(layer->window, &window)) return NULL;
        if (FAILED(DwmGetWindowAttribute(layer->window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof frame)))
            frame = window;
    }

    HTHUMBNAIL thumb = NULL;
    if (FAILED(DwmRegisterThumbnail(overlay, layer->window, &thumb))) return NULL;

    // A thumbnail shows the window's visible frame, without the invisible resize border
    // around it. Its size tells us if this one is the exception and shows the whole window.
    *rect = frame;
    SIZE size;
    if (SUCCEEDED(DwmQueryThumbnailSourceSize(thumb, &size)) && !same_size(&frame, &size) && same_size(&window, &size))
        *rect = window;
    OffsetRect(rect, -area.left, -area.top);
    return thumb;
}

// Thumbnails stack in the order they are registered, so a page's layers go in bottom first.
static void register_page(int index)
{
    const Page *page = &strip->pages[index];
    Drawn *d = &drawn[index];
    d->registered = true;
    if (page->layer_count == 0) return;

    d->thumbs = calloc((size_t)page->layer_count, sizeof *d->thumbs);
    d->rects = calloc((size_t)page->layer_count, sizeof *d->rects);
    if (!d->thumbs || !d->rects) {
        free(d->thumbs);
        free(d->rects);
        d->thumbs = NULL;
        d->rects = NULL;
        return;
    }
    for (int k = 0; k < page->layer_count; k++) d->thumbs[k] = register_layer(&page->layers[k], &d->rects[k]);
}

static void place(int index, int dx)
{
    Drawn *d = &drawn[index];
    if (!d->registered) register_page(index);
    if (!d->thumbs) return;

    for (int k = 0; k < strip->pages[index].layer_count; k++) {
        if (!d->thumbs[k]) continue;
        DWM_THUMBNAIL_PROPERTIES props;
        ZeroMemory(&props, sizeof props);
        props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_OPACITY | DWM_TNP_VISIBLE;
        props.rcDestination = d->rects[k];
        OffsetRect(&props.rcDestination, dx, 0);
        props.opacity = 255;
        props.fVisible = TRUE;
        DwmUpdateThumbnailProperties(d->thumbs[k], &props);
    }
}

static void conceal(int index)
{
    Drawn *d = &drawn[index];
    if (!d->thumbs) return;
    for (int k = 0; k < strip->pages[index].layer_count; k++) {
        if (!d->thumbs[k]) continue;
        DWM_THUMBNAIL_PROPERTIES props;
        ZeroMemory(&props, sizeof props);
        props.dwFlags = DWM_TNP_VISIBLE;
        props.fVisible = FALSE;
        DwmUpdateThumbnailProperties(d->thumbs[k], &props);
    }
}

static void add_backdrop(HWND source)
{
    RECT sr;
    HTHUMBNAIL thumb = NULL;
    if (!source || backdrop_count == 2 || !GetWindowRect(source, &sr)) return;
    if (FAILED(DwmRegisterThumbnail(overlay, source, &thumb))) return;

    DWM_THUMBNAIL_PROPERTIES props;
    ZeroMemory(&props, sizeof props);
    props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_OPACITY | DWM_TNP_VISIBLE;
    SetRect(&props.rcDestination, 0, 0, area.right - area.left, area.bottom - area.top);
    props.rcSource = area;
    OffsetRect(&props.rcSource, -sr.left, -sr.top);
    props.opacity = 255;
    props.fVisible = TRUE;
    DwmUpdateThumbnailProperties(thumb, &props);
    backdrop[backdrop_count++] = thumb;
}

typedef struct {
    HWND icons, wallpaper;
} DesktopWindows;

static BOOL CALLBACK find_desktop(HWND h, LPARAM param)
{
    DesktopWindows *found = (DesktopWindows *)param;
    WCHAR name[32];
    GetClassNameW(h, name, 32);
    if (wcscmp(name, L"WorkerW") != 0 || !IsWindowVisible(h)) return TRUE;

    RECT r;
    if (FindWindowExW(h, NULL, L"SHELLDLL_DefView", NULL)) {
        found->icons = h;
    } else if (!found->wallpaper && GetWindowRect(h, &r) &&
               r.left <= area.left && r.top <= area.top && r.right >= area.right && r.bottom >= area.bottom) {
        found->wallpaper = h;
    }
    return TRUE;
}

// The desktop goes in first, underneath everything. Depending on the Windows build the
// wallpaper lives inside Progman or in a separate WorkerW window behind the icons; this
// draws whichever of them exist.
static void register_backdrop(void)
{
    DesktopWindows found = {NULL, NULL};
    EnumWindows(find_desktop, (LPARAM)&found);
    if (!found.icons) found.icons = FindWindowW(L"Progman", NULL);

    add_backdrop(found.wallpaper);
    add_backdrop(found.icons);
}

void overlay_open(const RECT *new_area, const Strip *new_strip)
{
    overlay_dismiss();

    area = *new_area;
    drawn = calloc((size_t)new_strip->count + 1, sizeof *drawn);
    if (!drawn) return;
    strip = new_strip;
    shown_a = shown_b = -1;

    SetWindowPos(overlay, HWND_TOPMOST, area.left, area.top, area.right - area.left, area.bottom - area.top,
                 SWP_NOACTIVATE);
    if (SHOW_DESKTOP_BACKDROP) register_backdrop();
    open = true;
}

void overlay_render(double position)
{
    if (!open || strip->count == 0) return;

    int width = area.right - area.left;
    double page = floor(position);
    int offset = -(int)round((position - page) * width);
    int a = wrap_index((long long)page, strip->count);
    int b = offset != 0 ? wrap_index((long long)page + 1, strip->count) : -1;

    if (shown_a >= 0 && shown_a != a && shown_a != b) conceal(shown_a);
    if (shown_b >= 0 && shown_b != a && shown_b != b) conceal(shown_b);
    place(a, offset);
    if (b >= 0) place(b, offset + width);
    shown_a = a;
    shown_b = b;

    if (!showing) {
        ShowWindow(overlay, SW_SHOWNOACTIVATE);
        showing = true;
    }
}

void overlay_stay_on_top(void)
{
    SetWindowPos(overlay, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void overlay_dismiss(void)
{
    if (showing) {
        ShowWindow(overlay, SW_HIDE);
        showing = false;
    }
    if (drawn) {
        for (int i = 0; i < strip->count; i++) {
            if (drawn[i].thumbs) {
                for (int k = 0; k < strip->pages[i].layer_count; k++)
                    if (drawn[i].thumbs[k]) DwmUnregisterThumbnail(drawn[i].thumbs[k]);
            }
            free(drawn[i].thumbs);
            free(drawn[i].rects);
        }
        free(drawn);
        drawn = NULL;
    }
    for (int i = 0; i < backdrop_count; i++) DwmUnregisterThumbnail(backdrop[i]);
    backdrop_count = 0;
    strip = NULL;
    open = false;
}
