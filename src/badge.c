#include "badge.h"

#include <math.h>

#include <dwmapi.h>

#define BADGE_SIZE_DIP 44 // diameter at 100% scaling
#define APPCOMMAND_BACK 1 // APPCOMMAND_BROWSER_BACKWARD
#define APPCOMMAND_FORWARD 2

static HWND badge;      // layered window the arrow is drawn in
static HWND target;     // the File Explorer window being navigated
static RECT target_rect;
static int size;        // arrow diameter in pixels for the target's monitor

static HDC memory_dc;
static HBITMAP bitmap;
static uint32_t *pixels;
static int bitmap_size;
static int drawn_direction;
static bool drawn_armed;
static bool showing;

void badge_init(HWND window)
{
    badge = window;
}

static double clamp01(double v)
{
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

// Distance from point p to the line segment a-b.
static double segment_distance(double px, double py, double ax, double ay, double bx, double by)
{
    double vx = bx - ax, vy = by - ay;
    double t = clamp01(((px - ax) * vx + (py - ay) * vy) / (vx * vx + vy * vy));
    double dx = px - (ax + t * vx), dy = py - (ay + t * vy);
    return sqrt(dx * dx + dy * dy);
}

// A filled circle with a chevron, drawn by measuring each pixel's distance to the shapes;
// the fractional part of that distance gives smooth edges without any graphics library.
void badge_draw(uint32_t *out, int n, int direction, bool armed)
{
    double c = n / 2.0, radius = n / 2.0 - 1.0;
    double flip = direction == NAV_FORWARD ? -1 : 1; // the chevron points the way you go
    double tip_x = c - flip * radius * 0.20, end_x = c + flip * radius * 0.14, reach = radius * 0.34;
    double stroke = radius * 0.085;

    // Resting: dark with a soft white arrow. Armed: blue with a bright arrow.
    double fill_r = armed ? 40 : 38, fill_g = armed ? 132 : 38, fill_b = armed ? 240 : 42;
    double fill_alpha = armed ? 1.0 : 0.90, arrow_strength = armed ? 1.0 : 0.82;

    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            double px = x + 0.5, py = y + 0.5;
            double from_centre = sqrt((px - c) * (px - c) + (py - c) * (py - c));
            double inside = clamp01(radius - from_centre + 0.5);

            double to_arrow = fmin(segment_distance(px, py, tip_x, c, end_x, c - reach),
                                   segment_distance(px, py, tip_x, c, end_x, c + reach));
            double arrow = clamp01(stroke - to_arrow + 0.5) * arrow_strength;
            // A faint rim keeps the dark resting badge visible on a dark window.
            if (!armed) arrow = fmax(arrow, clamp01(1.5 - fabs(radius - 1.0 - from_centre)) * 0.28);

            double alpha = inside * fill_alpha;
            double r = fill_r + (255 - fill_r) * arrow;
            double g = fill_g + (255 - fill_g) * arrow;
            double b = fill_b + (255 - fill_b) * arrow;
            out[y * n + x] = ((uint32_t)(alpha * 255 + 0.5) << 24) | ((uint32_t)(r * alpha + 0.5) << 16) |
                             ((uint32_t)(g * alpha + 0.5) << 8) | (uint32_t)(b * alpha + 0.5);
        }
    }
}

static bool ensure_bitmap(int n)
{
    if (bitmap && bitmap_size == n) return true;
    if (!memory_dc) memory_dc = CreateCompatibleDC(NULL);
    if (!memory_dc) return false;

    BITMAPINFO info;
    ZeroMemory(&info, sizeof info);
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = n;
    info.bmiHeader.biHeight = -n; // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    HBITMAP fresh = CreateDIBSection(memory_dc, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!fresh) return false;
    SelectObject(memory_dc, fresh);
    if (bitmap) DeleteObject(bitmap);
    bitmap = fresh;
    pixels = bits;
    bitmap_size = n;
    drawn_direction = NAV_NONE;
    return true;
}

bool badge_begin(void *ctx)
{
    (void)ctx;
    HWND front = GetForegroundWindow();
    WCHAR name[32];
    if (!front || !GetClassNameW(front, name, 32) || wcscmp(name, L"CabinetWClass") != 0) return false; // not a folder

    if (FAILED(DwmGetWindowAttribute(front, DWMWA_EXTENDED_FRAME_BOUNDS, &target_rect, sizeof target_rect)) &&
        !GetWindowRect(front, &target_rect))
        return false;

    target = front;
    size = MulDiv(BADGE_SIZE_DIP, (int)GetDpiForWindow(front), 96);
    return ensure_bitmap(size);
}

void badge_progress(void *ctx, double amount)
{
    (void)ctx;
    if (!target || !bitmap) return;

    double pull = clamp01(fabs(amount));
    if (pull < 0.02) {
        if (showing) {
            ShowWindow(badge, SW_HIDE);
            showing = false;
        }
        return;
    }

    int direction = amount > 0 ? NAV_BACK : NAV_FORWARD;
    bool armed = fabs(amount) >= 1;
    if (direction != drawn_direction || armed != drawn_armed) {
        badge_draw(pixels, size, direction, armed);
        drawn_direction = direction;
        drawn_armed = armed;
    }

    // Slides in from the window's edge, easing out as it nears its resting place.
    double eased = 1 - (1 - pull) * (1 - pull);
    int travel = (int)(eased * (size + size / 3));
    POINT position;
    position.x = direction == NAV_BACK ? target_rect.left - size + travel : target_rect.right - travel;
    position.y = (target_rect.top + target_rect.bottom - size) / 2;

    SIZE extent = {size, size};
    POINT origin = {0, 0};
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, (BYTE)(clamp01(pull * 2.5) * 255), AC_SRC_ALPHA};
    UpdateLayeredWindow(badge, NULL, &position, &extent, memory_dc, &origin, 0, &blend, ULW_ALPHA);

    if (!showing) {
        SetWindowPos(badge, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        showing = true;
    }
}

void badge_finish(void *ctx, int direction)
{
    (void)ctx;
    if (showing) {
        ShowWindow(badge, SW_HIDE);
        showing = false;
    }
    // The same message a mouse's back and forward buttons produce.
    if (target && direction != NAV_NONE && IsWindow(target))
        PostMessageW(target, WM_APPCOMMAND, (WPARAM)target,
                     MAKELPARAM(0, direction == NAV_BACK ? APPCOMMAND_BACK : APPCOMMAND_FORWARD));
    target = NULL;
}
