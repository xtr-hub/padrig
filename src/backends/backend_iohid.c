/* backend_iohid.c — experimental macOS virtual HID gamepad (IOHIDUserDevice).
 *
 * This backend fails closed with a clear diagnostic when the OS denies
 * virtual HID creation (TCC / Input Monitoring / missing entitlement).
 * It never attempts to bypass TCC, AMFI or SIP. On non-Apple platforms it
 * compiles to an "unavailable" stub. */
#define _POSIX_C_SOURCE 200809L
#include "vpad/backend.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__)

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hid/IOHIDDevice.h>

#if defined(__has_include)
#  if __has_include(<IOKit/hid/IOHIDUserDevice.h>)
#    include <IOKit/hid/IOHIDUserDevice.h>
#    define VPAD_HAS_IOHIDUSERDEVICE_HEADER 1
#  endif
#endif
#ifndef VPAD_HAS_IOHIDUSERDEVICE_HEADER
typedef struct __IOHIDUserDevice *IOHIDUserDeviceRef;
extern IOHIDUserDeviceRef IOHIDUserDeviceCreate(CFAllocatorRef allocator,
                                                CFDictionaryRef properties);
#endif

/* Report: 16 buttons (2 bytes) + 6 x 8-bit absolute axes (6 bytes) = 8 bytes. */
static const uint8_t kReportDescriptor[] = {
    0x05, 0x01,        /* Usage Page (Generic Desktop) */
    0x09, 0x05,        /* Usage (Game Pad) */
    0xA1, 0x01,        /* Collection (Application) */
    0x05, 0x09,        /*   Usage Page (Button) */
    0x19, 0x01,        /*   Usage Minimum (1) */
    0x29, 0x10,        /*   Usage Maximum (16) */
    0x15, 0x00,        /*   Logical Minimum (0) */
    0x25, 0x01,        /*   Logical Maximum (1) */
    0x75, 0x01,        /*   Report Size (1) */
    0x95, 0x10,        /*   Report Count (16) */
    0x81, 0x02,        /*   Input (Data, Variable, Absolute) */
    0x05, 0x01,        /*   Usage Page (Generic Desktop) */
    0x09, 0x30,        /*   Usage (X) */
    0x09, 0x31,        /*   Usage (Y) */
    0x09, 0x32,        /*   Usage (Z) */
    0x09, 0x33,        /*   Usage (Rx) */
    0x09, 0x34,        /*   Usage (Ry) */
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
    int failed;
} iohid_ctx_t;

static uint8_t axis8(int16_t v) {
    /* map -32768..32767 into 0..255 */
    int32_t shifted = (int32_t)v + 32768;
    if (shifted < 0) shifted = 0;
    if (shifted > 65535) shifted = 65535;
    return (uint8_t)(shifted >> 8);
}

static int iohid_send_report(iohid_ctx_t *ctx, const vpad_device_t *device) {
    if (!ctx || !ctx->device) return -1;
    uint8_t report[8];
    const vpad_state_t *s = &device->state;
    report[0] = (uint8_t)(s->buttons & 0xffU);
    report[1] = (uint8_t)((s->buttons >> 8) & 0xffU);
    report[2] = axis8(s->left_x);
    report[3] = axis8(s->left_y);
    report[4] = axis8(s->right_x);
    report[5] = axis8(s->right_y);
    report[6] = s->left_trigger;
    report[7] = s->right_trigger;
    IOReturn kr = IOHIDDeviceSetReport((IOHIDDeviceRef)ctx->device, kIOHIDReportTypeInput,
                                       0, report, (CFIndex)sizeof(report));
    if (kr != kIOReturnSuccess) {
        fprintf(stderr, "iohid: IOHIDDeviceSetReport failed: 0x%x\n", (unsigned)kr);
        return -1;
    }
    return 0;
}

static int iohid_connect(void *vctx, double time_s, const vpad_device_t *device) {
    (void)time_s;
    return iohid_send_report((iohid_ctx_t *)vctx, device);
}

static int iohid_update(void *vctx, double time_s, const vpad_device_t *device) {
    (void)time_s;
    return iohid_send_report((iohid_ctx_t *)vctx, device);
}

static int iohid_disconnect(void *vctx, double time_s, const vpad_device_t *device) {
    (void)time_s;
    iohid_ctx_t *ctx = (iohid_ctx_t *)vctx;
    if (!ctx || !ctx->device || !device) return 0;
    vpad_device_t neutral = *device;
    vpad_device_neutral(&neutral);
    return iohid_send_report(ctx, &neutral);
}

static void iohid_close(void *vctx) {
    iohid_ctx_t *ctx = (iohid_ctx_t *)vctx;
    if (!ctx) return;
    if (ctx->device) CFRelease(ctx->device);
    free(ctx);
}

static const vpad_backend_ops_t kIohidOps = {
    iohid_connect, iohid_disconnect, iohid_update, iohid_close
};

vpad_backend_t *vpad_backend_iohid_open(const vpad_device_t *initial, char *err, size_t errcap) {
    (void)initial;
    CFMutableDictionaryRef props = CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!props) {
        if (err && errcap) snprintf(err, errcap, "iohid: cannot allocate properties dictionary");
        return NULL;
    }
    CFDataRef desc = CFDataCreate(kCFAllocatorDefault, kReportDescriptor,
                                  (CFIndex)sizeof(kReportDescriptor));
    int page = 0x01, usage = 0x05, vid = 0x1234, pid = 0x5678, ver = 0x0100;
    CFNumberRef n_page = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &page);
    CFNumberRef n_usage = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &usage);
    CFNumberRef n_vid = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &vid);
    CFNumberRef n_pid = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &pid);
    CFNumberRef n_ver = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &ver);
    CFStringRef s_prod = CFSTR("vpad virtual gamepad");
    CFStringRef s_trans = CFSTR("Virtual");
    if (!desc || !n_page || !n_usage || !n_vid || !n_pid || !n_ver) {
        if (desc) CFRelease(desc);
        if (n_page) CFRelease(n_page);
        if (n_usage) CFRelease(n_usage);
        if (n_vid) CFRelease(n_vid);
        if (n_pid) CFRelease(n_pid);
        if (n_ver) CFRelease(n_ver);
        CFRelease(props);
        if (err && errcap) snprintf(err, errcap, "iohid: out of memory building properties");
        return NULL;
    }
    CFDictionarySetValue(props, CFSTR("ReportDescriptor"), desc);
    CFDictionarySetValue(props, CFSTR("PrimaryUsagePage"), n_page);
    CFDictionarySetValue(props, CFSTR("PrimaryUsage"), n_usage);
    CFDictionarySetValue(props, CFSTR("VendorID"), n_vid);
    CFDictionarySetValue(props, CFSTR("ProductID"), n_pid);
    CFDictionarySetValue(props, CFSTR("VersionNumber"), n_ver);
    CFDictionarySetValue(props, CFSTR("Product"), s_prod);
    CFDictionarySetValue(props, CFSTR("Transport"), s_trans);
    CFRelease(desc);
    CFRelease(n_page);
    CFRelease(n_usage);
    CFRelease(n_vid);
    CFRelease(n_pid);
    CFRelease(n_ver);

    IOHIDUserDeviceRef dev = IOHIDUserDeviceCreate(kCFAllocatorDefault, props);
    CFRelease(props);
    if (!dev) {
        if (err && errcap)
            snprintf(err, errcap,
                     "iohid: IOHIDUserDeviceCreate failed (virtual HID requires Input Monitoring "
                     "permission / HID entitlement; see docs/backends.md)");
        return NULL;
    }
    iohid_ctx_t *ctx = (iohid_ctx_t *)calloc(1, sizeof(*ctx));
    if (!ctx) {
        CFRelease(dev);
        if (err && errcap) snprintf(err, errcap, "iohid: out of memory");
        return NULL;
    }
    ctx->device = dev;
    vpad_backend_t *b = vpad_backend_new(&kIohidOps, ctx);
    if (!b) {
        CFRelease(dev);
        free(ctx);
        if (err && errcap) snprintf(err, errcap, "iohid: out of memory");
    }
    return b;
}

#else /* !__APPLE__ */

vpad_backend_t *vpad_backend_iohid_open(const vpad_device_t *initial, char *err, size_t errcap) {
    (void)initial;
    if (err && errcap)
        snprintf(err, errcap, "iohid: backend requires macOS IOKit (unavailable on this platform)");
    return NULL;
}

#endif
