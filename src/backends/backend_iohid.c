/* backend_iohid.c — experimental macOS virtual HID gamepad (IOHIDUserDevice).
 *
 * This backend is the direct, entitlement-gated path: creating an
 * IOHIDUserDevice needs the restricted entitlement
 * "com.apple.developer.hid.virtual.device", which must come from a signed
 * provisioning profile. On systems or builds without it, this backend fails
 * closed with an actionable diagnostic. It never attempts to bypass TCC, AMFI
 * or SIP. Use the "ojd" backend for a working virtual gamepad on stock macOS.
 *
 * On non-Apple platforms it compiles to an "unavailable" stub. */
#define _POSIX_C_SOURCE 200809L
#include "padrig/backend.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__) && defined(PADRIG_WITH_IOHID)

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hid/IOHIDKeys.h>
#include <dispatch/dispatch.h>
#include <mach/mach_time.h>
#include <stdint.h>

#if defined(__has_include)
#  if __has_include(<IOKit/hidsystem/IOHIDUserDevice.h>)
#    include <IOKit/hidsystem/IOHIDUserDevice.h>
#    define PADRIG_HAS_IOHIDUSERDEVICE_HEADER 1
#  endif
#endif

#ifndef PADRIG_HAS_IOHIDUSERDEVICE_HEADER
typedef struct __IOHIDUserDevice *IOHIDUserDeviceRef;
extern IOHIDUserDeviceRef IOHIDUserDeviceCreateWithProperties(CFAllocatorRef allocator,
                                                              CFDictionaryRef properties,
                                                              IOOptionBits options);
extern void IOHIDUserDeviceSetDispatchQueue(IOHIDUserDeviceRef device, dispatch_queue_t queue);
extern void IOHIDUserDeviceSetCancelHandler(IOHIDUserDeviceRef device, dispatch_block_t handler);
extern void IOHIDUserDeviceActivate(IOHIDUserDeviceRef device);
extern void IOHIDUserDeviceCancel(IOHIDUserDeviceRef device);
extern IOReturn IOHIDUserDeviceHandleReportWithTimeStamp(IOHIDUserDeviceRef device,
                                                         uint64_t timestamp,
                                                         const uint8_t *report,
                                                         CFIndex reportLength);
#define PADRIG_IOHID_CREATE_ON_ACTIVATE ((IOOptionBits)1)
#else
#define PADRIG_IOHID_CREATE_ON_ACTIVATE ((IOOptionBits)IOHIDUserDeviceOptionsCreateOnActivate)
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
    dispatch_queue_t queue;
    dispatch_semaphore_t cancelled;
} iohid_ctx_t;

static uint8_t axis8(int16_t v) {
    /* Map -32768..32767 into 0..255 (128 is center). */
    int32_t shifted = (int32_t)v + 32768;
    if (shifted < 0) shifted = 0;
    if (shifted > 65535) shifted = 65535;
    return (uint8_t)(shifted >> 8);
}

static int iohid_send_report(iohid_ctx_t *ctx, const padrig_device_t *device) {
    if (!ctx || !ctx->device || !device) return -1;
    uint8_t report[8];
    const padrig_state_t *s = &device->state;
    report[0] = (uint8_t)(s->buttons & 0xffU);
    report[1] = (uint8_t)((s->buttons >> 8) & 0xffU);
    report[2] = axis8(s->left_x);
    report[3] = axis8(s->left_y);
    report[4] = axis8(s->right_x);
    report[5] = axis8(s->right_y);
    report[6] = s->left_trigger;
    report[7] = s->right_trigger;
    IOReturn kr = IOHIDUserDeviceHandleReportWithTimeStamp(ctx->device, mach_absolute_time(),
                                                            report, (CFIndex)sizeof(report));
    if (kr != kIOReturnSuccess) {
        fprintf(stderr, "iohid: IOHIDUserDeviceHandleReportWithTimeStamp failed: 0x%x\n",
                (unsigned)kr);
        return -1;
    }
    return 0;
}

static int iohid_connect(void *vctx, double time_s, const padrig_device_t *device) {
    (void)time_s;
    return iohid_send_report((iohid_ctx_t *)vctx, device);
}

static int iohid_update(void *vctx, double time_s, const padrig_device_t *device) {
    (void)time_s;
    return iohid_send_report((iohid_ctx_t *)vctx, device);
}

static int iohid_disconnect(void *vctx, double time_s, const padrig_device_t *device) {
    (void)time_s;
    iohid_ctx_t *ctx = (iohid_ctx_t *)vctx;
    if (!ctx || !ctx->device || !device) return 0;
    padrig_device_t neutral = *device;
    padrig_device_neutral(&neutral);
    neutral.connected = true;
    return iohid_send_report(ctx, &neutral);
}

static void iohid_ctx_free(iohid_ctx_t *ctx) {
    if (!ctx) return;
    if (ctx->device) {
        IOHIDUserDeviceCancel(ctx->device);
        if (ctx->cancelled) {
            (void)dispatch_semaphore_wait(ctx->cancelled,
                                          dispatch_time(DISPATCH_TIME_NOW,
                                                        (int64_t)(2 * NSEC_PER_SEC)));
        }
        CFRelease(ctx->device);
    }
#if defined(OS_OBJECT_USE_OBJC) && OS_OBJECT_USE_OBJC
    /* Dispatch objects are managed by the Objective-C runtime in that mode. */
#else
    if (ctx->queue) dispatch_release(ctx->queue);
    if (ctx->cancelled) dispatch_release(ctx->cancelled);
#endif
    free(ctx);
}

static void iohid_close(void *vctx) {
    iohid_ctx_free((iohid_ctx_t *)vctx);
}

static const padrig_backend_ops_t kIohidOps = {
    iohid_connect, iohid_disconnect, iohid_update, iohid_close
};

static int set_int_property(CFMutableDictionaryRef props, CFStringRef key, int value) {
    CFNumberRef number = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &value);
    if (!number) return -1;
    CFDictionarySetValue(props, key, number);
    CFRelease(number);
    return 0;
}

padrig_backend_t *padrig_backend_iohid_open(const padrig_device_t *initial, char *err, size_t errcap) {
    (void)initial;
    CFMutableDictionaryRef props = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!props) {
        if (err && errcap) snprintf(err, errcap, "iohid: cannot allocate properties dictionary");
        return NULL;
    }
    CFDataRef desc = CFDataCreate(kCFAllocatorDefault, kReportDescriptor,
                                  (CFIndex)sizeof(kReportDescriptor));
    int failed = desc == NULL;
    if (!failed) CFDictionarySetValue(props, CFSTR(kIOHIDReportDescriptorKey), desc);
    failed |= set_int_property(props, CFSTR(kIOHIDPrimaryUsagePageKey), 0x01) != 0;
    failed |= set_int_property(props, CFSTR(kIOHIDPrimaryUsageKey), 0x05) != 0;
    failed |= set_int_property(props, CFSTR(kIOHIDVendorIDKey), 0x1234) != 0;
    failed |= set_int_property(props, CFSTR(kIOHIDProductIDKey), 0x5678) != 0;
    failed |= set_int_property(props, CFSTR(kIOHIDVersionNumberKey), 0x0100) != 0;
    CFDictionarySetValue(props, CFSTR(kIOHIDProductKey), CFSTR("padrig virtual gamepad"));
    CFDictionarySetValue(props, CFSTR(kIOHIDManufacturerKey), CFSTR("padrig"));
    CFDictionarySetValue(props, CFSTR(kIOHIDTransportKey), CFSTR("Virtual"));
    if (desc) CFRelease(desc);
    if (failed) {
        CFRelease(props);
        if (err && errcap) snprintf(err, errcap, "iohid: out of memory building properties");
        return NULL;
    }

    IOHIDUserDeviceRef dev = IOHIDUserDeviceCreateWithProperties(kCFAllocatorDefault, props,
                                                                  PADRIG_IOHID_CREATE_ON_ACTIVATE);
    CFRelease(props);
    if (!dev) {
        if (err && errcap)
            snprintf(err, errcap,
                     "iohid: IOHIDUserDeviceCreateWithProperties failed: macOS requires the "
                     "com.apple.developer.hid.virtual.device entitlement from a signed "
                     "provisioning profile (ad-hoc signing is rejected by AMFI; Input Monitoring "
                     "alone is not enough). Use --backend ojd for a working virtual gamepad.");
        return NULL;
    }

    iohid_ctx_t *ctx = (iohid_ctx_t *)calloc(1, sizeof(*ctx));
    if (!ctx) {
        CFRelease(dev);
        if (err && errcap) snprintf(err, errcap, "iohid: out of memory");
        return NULL;
    }
    ctx->queue = dispatch_queue_create("org.padrig.iohid", DISPATCH_QUEUE_SERIAL);
    ctx->cancelled = dispatch_semaphore_create(0);
    if (!ctx->queue || !ctx->cancelled) {
#if !defined(OS_OBJECT_USE_OBJC) || !OS_OBJECT_USE_OBJC
        if (ctx->queue) dispatch_release(ctx->queue);
        if (ctx->cancelled) dispatch_release(ctx->cancelled);
#endif
        free(ctx);
        CFRelease(dev);
        if (err && errcap) snprintf(err, errcap, "iohid: cannot create dispatch objects");
        return NULL;
    }
    ctx->device = dev;
    dispatch_semaphore_t cancelled = ctx->cancelled;
    IOHIDUserDeviceSetCancelHandler(dev, ^{
        dispatch_semaphore_signal(cancelled);
    });
    IOHIDUserDeviceSetDispatchQueue(dev, ctx->queue);
    IOHIDUserDeviceActivate(dev);

    padrig_backend_t *backend = padrig_backend_new(&kIohidOps, ctx);
    if (!backend) {
        iohid_ctx_free(ctx);
        if (err && errcap) snprintf(err, errcap, "iohid: out of memory");
    }
    return backend;
}

#else /* !__APPLE__ or PADRIG_WITH_IOHID not enabled */

padrig_backend_t *padrig_backend_iohid_open(const padrig_device_t *initial, char *err, size_t errcap) {
    (void)initial;
    if (err && errcap)
        snprintf(err, errcap, "iohid: backend requires macOS IOKit (unavailable on this platform)");
    return NULL;
}

#endif
