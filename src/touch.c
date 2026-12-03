#include "touch.h"

#include <stdlib.h>

#include <hidsdi.h>
#include <hidpi.h>

#define PAGE_GENERIC     0x01
#define PAGE_DIGITIZER   0x0D
#define USAGE_TOUCHPAD   0x05
#define USAGE_X          0x30
#define USAGE_Y          0x31
#define USAGE_TIP_SWITCH 0x42
#define USAGE_CONTACT_ID 0x51
#define USAGE_CONTACT_COUNT 0x54

#define MAX_DEVICES 8
#define MAX_FINGERS 10

typedef struct {
    HANDLE handle;
    PHIDP_PREPARSED_DATA preparsed; // NULL if the device could not be read
    USHORT fingers[MAX_FINGERS];    // link collections that hold one finger each
    int finger_count;
    int width;                      // logical X range, 0 if unknown
} Device;

static Device devices[MAX_DEVICES];
static int device_count;

static BYTE *buffer;
static UINT buffer_size;

static Contact frame[MAX_FINGERS];
static int frame_count;
static int remaining;

bool touch_register(HWND window)
{
    RAWINPUTDEVICE rid;
    rid.usUsagePage = PAGE_DIGITIZER;
    rid.usUsage = USAGE_TOUCHPAD;
    rid.dwFlags = RIDEV_INPUTSINK; // receive input while in the background
    rid.hwndTarget = window;
    return RegisterRawInputDevices(&rid, 1, sizeof rid) != FALSE;
}

static int by_value(const void *a, const void *b)
{
    return (int)*(const USHORT *)a - (int)*(const USHORT *)b;
}

static void describe(Device *d)
{
    HIDP_VALUE_CAPS caps[16];
    USHORT n = 16;

    // Ask the device which collections describe a finger instead of assuming 1..5.
    if (HidP_GetSpecificValueCaps(HidP_Input, PAGE_DIGITIZER, 0, USAGE_CONTACT_ID, caps, &n, d->preparsed)
        == HIDP_STATUS_SUCCESS) {
        for (int i = 0; i < n && d->finger_count < MAX_FINGERS; i++) {
            bool seen = false;
            for (int k = 0; k < d->finger_count; k++) seen |= d->fingers[k] == caps[i].LinkCollection;
            if (!seen) d->fingers[d->finger_count++] = caps[i].LinkCollection;
        }
        qsort(d->fingers, (size_t)d->finger_count, sizeof d->fingers[0], by_value);
    }
    if (d->finger_count == 0) {
        for (USHORT link = 1; link <= 5; link++) d->fingers[d->finger_count++] = link;
    }

    n = 16;
    if (HidP_GetSpecificValueCaps(HidP_Input, PAGE_GENERIC, 0, USAGE_X, caps, &n, d->preparsed)
        == HIDP_STATUS_SUCCESS) {
        for (int i = 0; i < n; i++) {
            if (caps[i].LogicalMax > caps[i].LogicalMin) {
                d->width = caps[i].LogicalMax - caps[i].LogicalMin;
                break;
            }
        }
    }
}

static Device *find_device(HANDLE handle)
{
    for (int i = 0; i < device_count; i++)
        if (devices[i].handle == handle) return devices[i].preparsed ? &devices[i] : NULL;
    if (device_count == MAX_DEVICES) return NULL;

    Device *d = &devices[device_count++];
    ZeroMemory(d, sizeof *d);
    d->handle = handle;

    UINT size = 0;
    GetRawInputDeviceInfoW(handle, RIDI_PREPARSEDDATA, NULL, &size);
    if (size == 0) return NULL;
    void *data = malloc(size); // kept for the life of the process
    if (!data) return NULL;
    if (GetRawInputDeviceInfoW(handle, RIDI_PREPARSEDDATA, data, &size) != size) {
        free(data);
        return NULL;
    }
    d->preparsed = (PHIDP_PREPARSED_DATA)data;
    describe(d);
    return d;
}

static bool value(const Device *d, BYTE *report, ULONG length, USAGE page, USHORT link, USAGE usage, ULONG *out)
{
    return HidP_GetUsageValue(HidP_Input, page, link, usage, out, d->preparsed, (PCHAR)report, length)
           == HIDP_STATUS_SUCCESS;
}

// A finger that has just lifted is still reported once, with its tip switch off.
static bool touching(const Device *d, BYTE *report, ULONG length, USHORT link)
{
    USAGE usages[16];
    ULONG n = 16;
    if (HidP_GetUsages(HidP_Input, PAGE_DIGITIZER, link, usages, &n, d->preparsed, (PCHAR)report, length)
        != HIDP_STATUS_SUCCESS)
        return true; // can't tell: assume touching
    for (ULONG i = 0; i < n; i++)
        if (usages[i] == USAGE_TIP_SWITCH) return true;
    return false;
}

static void parse_report(const Device *d, BYTE *report, ULONG length, TouchFrameFn on_frame)
{
    // Contact count is only non-zero in the first report of a frame.
    ULONG count = 0;
    if (value(d, report, length, PAGE_DIGITIZER, 0, USAGE_CONTACT_COUNT, &count) && count > 0) {
        remaining = (int)count;
        frame_count = 0;
    } else if (remaining == 0) {
        frame_count = 0;
        on_frame(frame, 0, d->width);
        return;
    }

    for (int i = 0; i < d->finger_count && remaining > 0; i++) {
        USHORT link = d->fingers[i];
        ULONG id, x, y;
        if (!value(d, report, length, PAGE_DIGITIZER, link, USAGE_CONTACT_ID, &id) ||
            !value(d, report, length, PAGE_GENERIC, link, USAGE_X, &x) ||
            !value(d, report, length, PAGE_GENERIC, link, USAGE_Y, &y))
            break;

        if (touching(d, report, length, link) && frame_count < MAX_FINGERS) {
            frame[frame_count].id = (int)id;
            frame[frame_count].x = (int)x;
            frame[frame_count].y = (int)y;
            frame_count++;
        }
        remaining--;
    }

    if (remaining == 0) on_frame(frame, frame_count, d->width);
}

void touch_handle_input(HRAWINPUT input, TouchFrameFn on_frame)
{
    UINT size = 0;
    GetRawInputData(input, RID_INPUT, NULL, &size, sizeof(RAWINPUTHEADER));
    if (size < sizeof(RAWINPUTHEADER) + 2 * sizeof(DWORD)) return;
    if (size > buffer_size) {
        BYTE *bigger = realloc(buffer, size);
        if (!bigger) return;
        buffer = bigger;
        buffer_size = size;
    }
    if (GetRawInputData(input, RID_INPUT, buffer, &size, sizeof(RAWINPUTHEADER)) != size) return;

    RAWINPUT *raw = (RAWINPUT *)buffer;
    if (raw->header.dwType != RIM_TYPEHID) return;

    DWORD report_size = raw->data.hid.dwSizeHid, reports = raw->data.hid.dwCount;
    BYTE *first = raw->data.hid.bRawData;
    if (report_size == 0 || reports == 0) return;
    if ((ULONGLONG)(first - buffer) + (ULONGLONG)report_size * reports > size) return;

    const Device *d = find_device(raw->header.hDevice);
    if (!d) return;

    for (DWORD i = 0; i < reports; i++) parse_report(d, first + i * report_size, report_size, on_frame);
}
