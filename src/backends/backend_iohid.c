#include "backend_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(VPAD_WITH_IOHID) && VPAD_WITH_IOHID
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hid/IOHIDKeys.h>
#include <IOKit/hidsystem/IOHIDUserDevice.h>
#include <mach/mach_time.h>

/*
 * Minimal 8-byte input report:
 *   byte 0..1 : 16 buttons (little-endian bitfield)
 *   byte 2    : left stick X  (0..255, 128 = center)
 *   byte 3    : left stick Y  (0..255, 128 = center)
 *   byte 4    : right stick X (0..255, 128 = center)
 *   byte 5    : right stick Y (0..255, 128 = center)
 *   byte 6    : left trigger (0..255)
 *   byte 7    : right trigger (0..255)
 */
static const uint8_t kReportDescriptor[] = {
    0x05, 0x01,        /* Usage Page (Generic Desktop) */
    0x09, 0x05,        /* Usage (Game Pad) */
    0xA1, 0x01,        /* Collection (Application) */
    0x85, 0x01,        /*   Report ID (1) */
    0x05, 0x09,        /*   Usage Page (Button) */
    0x19, 0x01,        /*   Usage Minimum (Button 1) */
    0x29, 0x10,        /*   Usage Maximum (Button 16) */
    0x15, 0x00,        /*   Logical Minimum (0) */
    0x25, 0x01,        /*   Logical Maximum (1) */
    0x75, 0x01,        /*   Report Size (1) */
    0x95, 0x10,        /*   Report Count (16) */
    0x81, 0x02,        /*   Input (Data, Variable, Absolute) */
    0x05, 0x01,        /*   Usage Page (Generic Desktop) */
    0x09, 0x30,        /*   Usage (X) */
    0x09, 0x31,        /*   Usage (Y) */
    0x09, 0x33,        /*   Usage (Rx) */
    0x09, 0x34,        /*   Usage (Ry) */
    0x09, 0x32,        /*   Usage (Z) */
    0x09, 0x35,        /*   Usage (Rz) */
    0x15, 0x00,        /*   Logical Minimum (0) */
    0x26, 0xFF, 0x00,  /*   Logical Maximum (255) */
    0x75, 0x08,        /*   Report Size (8) */
    0x95, 0x06,        /*   Report Count (6) */
    0x81, 0x02,        /*   Input (Data, Variable, Absolute) */
    0xC0               /* End Collection */
};

typedef struct {
    IOHIDUserDeviceRef device;
} iohid_ctx_t;

static CFNumberRef make_int(int value) {
    return CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &value);
}

static void set_int(CFMutableDictionaryRef dict, CFStringRef key, int value) {
    CFNumberRef number = make_int(value);
    if (!number) return;
    CFDictionarySetValue(dict, key, number);
    CFRelease(number);
}

static int hid_axis_to_u8(int16_t value) {
    int v = ((int)value + 32768) * 255 / 65535;
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return v;
}

static void fill_report(const vpad_device_t *device, uint8_t report[8]) {
    memset(report, 0, 8);
    report[0] = (uint8_t)(device->state.buttons & 0xFFu);
    report[1] = (uint8_t)((device->state.buttons >> 8) & 0xFFu);
    report[2] = (uint8_t)hid_axis_to_u8(device->state.left_x);
    report[3] = (uint8_t)hid_axis_to_u8(device->state.left_y);
    report[4] = (uint8_t)hid_axis_to_u8(device->state.right_x);
    report[5] = (uint8_t)hid_axis_to_u8(device->state.right_y);
    report[6] = device->state.left_trigger;
    report[7] = device->state.right_trigger;
}

static int send_report(iohid_ctx_t *ctx, const vpad_device_t *device) {
    if (!ctx->device) return -1;
    uint8_t report[8];
    fill_report(device, report);
    IOReturn rc = IOHIDUserDeviceHandleReportWithTimeStamp(ctx->device, mach_absolute_time(), report,
                                                            sizeof(report));
    return rc == kIOReturnSuccess ? 0 : -1;
}

static int iohid_connect(void *vctx, double time_s, const vpad_device_t *device) {
    (void)time_s;
    return send_report(vctx, device);
}

static int iohid_update(void *vctx, double time_s, const vpad_device_t *device) {
    (void)time_s;
    return send_report(vctx, device);
}

static int iohid_disconnect(void *vctx, double time_s, const vpad_device_t *device) {
    (void)time_s;
    vpad_device_t neutral = *device;
    vpad_device_connect(&neutral, false);
    neutral.connected = true;
    vpad_device_neutral(&neutral);
    (void)send_report(vctx, &neutral);
    return 0;
}

static void iohid_close(void *vctx) {
    iohid_ctx_t *ctx = vctx;
    if (!ctx) return;
    if (ctx->device) CFRelease(ctx->device);
    free(ctx);
}

vpad_backend_t *vpad_backend_iohid_open(const vpad_device_t *initial, char *err, size_t errcap) {
    (void)initial;
    CFMutableDictionaryRef props = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!props) {
        if (err && errcap) snprintf(err, errcap, "cannot allocate IOHID properties");
        return NULL;
    }

    CFDataRef descriptor = CFDataCreate(kCFAllocatorDefault, kReportDescriptor,
                                        (CFIndex)sizeof(kReportDescriptor));
    if (descriptor) {
        CFDictionarySetValue(props, CFSTR(kIOHIDReportDescriptorKey), descriptor);
        CFRelease(descriptor);
    }
    set_int(props, CFSTR(kIOHIDVendorIDKey), 0x045E);   /* Microsoft */
    set_int(props, CFSTR(kIOHIDProductIDKey), 0x028E);   /* Xbox 360 Controller */
    set_int(props, CFSTR(kIOHIDVersionNumberKey), 0x0114);
    set_int(props, CFSTR(kIOHIDPrimaryUsagePageKey), 0x01);
    set_int(props, CFSTR(kIOHIDPrimaryUsageKey), 0x05);
    CFStringRef product = CFSTR("vpad Virtual Gamepad");
    CFDictionarySetValue(props, CFSTR(kIOHIDProductKey), product);

    IOHIDUserDeviceRef device = IOHIDUserDeviceCreateWithProperties(kCFAllocatorDefault, props, 0);
    CFRelease(props);
    if (!device) {
        if (err && errcap) {
            snprintf(err, errcap,
                     "IOHIDUserDeviceCreateWithProperties failed (requires the "
                     "com.apple.developer.hid.virtual.device entitlement and Input Monitoring; "
                     "try --backend dump instead)");
        }
        return NULL;
    }

    iohid_ctx_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) {
        CFRelease(device);
        if (err && errcap) snprintf(err, errcap, "out of memory");
        return NULL;
    }
    ctx->device = device;
    static const vpad_backend_ops_t ops = {iohid_connect, iohid_disconnect, iohid_update, iohid_close};
    vpad_backend_t *backend = vpad_backend_new(&ops, ctx);
    if (!backend) {
        iohid_close(ctx);
        if (err && errcap) snprintf(err, errcap, "out of memory");
    }
    return backend;
}

#else /* !VPAD_WITH_IOHID */

vpad_backend_t *vpad_backend_iohid_open(const vpad_device_t *initial, char *err, size_t errcap) {
    (void)initial;
    if (err && errcap) snprintf(err, errcap, "iohid backend is only available on macOS builds");
    return NULL;
}

#endif
