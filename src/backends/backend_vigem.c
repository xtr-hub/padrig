/* backend_vigem.c: virtual Xbox 360 pad through the ViGEmBus driver (Windows).
 * Talks IOCTLs straight to the bus so no ViGEmClient.dll is needed; the driver
 * itself ships with the ViGEmBus installer. Wire state maps 1:1 onto XUSB.
 * Spec: "vigem".
 */
#ifdef _WIN32

#include "padrig/backend.h"

#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <setupapi.h>

/* GUID_DEVINTERFACE_BUSENUM_VIGEM from ViGEm's BusShared.h. */
static const GUID kVigemBusGuid = {
    0x96E42B22, 0xF5E9, 0x42F8,
    {0xB0, 0x43, 0xED, 0x0F, 0x93, 0x2F, 0x01, 0x4F}
};

#define VIGEM_COMMON_VERSION 0x0001
#define VIGEM_IOCTL(idx) \
    CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0x801 + (idx), METHOD_BUFFERED, FILE_WRITE_DATA)
#define IOCTL_VIGEM_PLUGIN_TARGET   VIGEM_IOCTL(0x000)
#define IOCTL_VIGEM_UNPLUG_TARGET   VIGEM_IOCTL(0x001)
#define IOCTL_VIGEM_CHECK_VERSION   VIGEM_IOCTL(0x002)
#define IOCTL_VIGEM_WAIT_READY      VIGEM_IOCTL(0x003)
#define IOCTL_XUSB_SUBMIT_REPORT    VIGEM_IOCTL(0x201)

/* Driver ABI, mirroring ViGEm's BusShared.h layouts. */
typedef struct {
    ULONG Size;
    ULONG SerialNo;
    ULONG TargetType;
    USHORT VendorId;
    USHORT ProductId;
} vigem_plugin_t;

typedef struct {
    ULONG Size;
    ULONG SerialNo;
} vigem_unplug_t;

typedef struct {
    ULONG Size;
    ULONG Version;
} vigem_version_t;

typedef struct {
    ULONG Size;
    ULONG SerialNo;
} vigem_wait_t;

typedef struct {
    USHORT Buttons;
    BYTE LeftTrigger;
    BYTE RightTrigger;
    SHORT ThumbLX;
    SHORT ThumbLY;
    SHORT ThumbRX;
    SHORT ThumbRY;
} vigem_xusb_report_t;

typedef struct {
    ULONG Size;
    ULONG SerialNo;
    vigem_xusb_report_t Report;
} vigem_submit_t;

typedef char vigem_plugin_abi_check[sizeof(vigem_plugin_t) == 16 ? 1 : -1];
typedef char vigem_submit_abi_check[sizeof(vigem_submit_t) == 20 ? 1 : -1];

typedef struct {
    HANDLE bus;
    ULONG serial;
    int plugged;
} vigem_ctx_t;

static void set_err(char *err, size_t errcap, const char *fmt, ...) {
    if (!err || errcap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errcap, fmt, ap);
    va_end(ap);
}

/* All bus IOCTLs are overlapped, like the reference client. Returns 0 on
 * success; on failure GetLastError() holds the win32 reason. */
static int vigem_ioctl(HANDLE bus, DWORD code, void *in, DWORD in_len) {
    OVERLAPPED ov;
    DWORD transferred = 0;
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (!ov.hEvent) return -1;
    BOOL ok = DeviceIoControl(bus, code, in, in_len, NULL, 0, &transferred, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        ok = GetOverlappedResult(bus, &ov, &transferred, TRUE);
    }
    DWORD err = ok ? 0 : GetLastError();
    CloseHandle(ov.hEvent);
    if (!ok) {
        SetLastError(err);
        return -1;
    }
    return 0;
}

static HANDLE vigem_open_bus(char *err, size_t errcap) {
    HDEVINFO set = SetupDiGetClassDevsA(&kVigemBusGuid, NULL, NULL,
                                        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) {
        set_err(err, errcap,
                "vigem: ViGEmBus not found; install it from "
                "https://github.com/nefarius/ViGEmBus/releases (see docs/windows.md)");
        return INVALID_HANDLE_VALUE;
    }
    HANDLE bus = INVALID_HANDLE_VALUE;
    int saw_interface = 0;
    DWORD open_err = 0;
    SP_DEVICE_INTERFACE_DATA ifdata;
    memset(&ifdata, 0, sizeof(ifdata));
    ifdata.cbSize = sizeof(ifdata);
    for (DWORD i = 0;
         SetupDiEnumDeviceInterfaces(set, NULL, &kVigemBusGuid, i, &ifdata);
         i++) {
        saw_interface = 1;
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailA(set, &ifdata, NULL, 0, &need, NULL);
        if (need == 0) continue;
        SP_DEVICE_INTERFACE_DETAIL_DATA_A *detail =
            (SP_DEVICE_INTERFACE_DETAIL_DATA_A *)malloc(need);
        if (!detail) continue;
        detail->cbSize = (DWORD)sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A);
        if (!SetupDiGetDeviceInterfaceDetailA(set, &ifdata, detail, need, &need, NULL)) {
            free(detail);
            continue;
        }
        bus = CreateFileA(detail->DevicePath, GENERIC_READ | GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                          FILE_ATTRIBUTE_NORMAL | FILE_FLAG_NO_BUFFERING |
                          FILE_FLAG_WRITE_THROUGH | FILE_FLAG_OVERLAPPED,
                          NULL);
        /* Capture here: the next enumeration call resets the error to 259. */
        if (bus == INVALID_HANDLE_VALUE) open_err = GetLastError();
        free(detail);
        if (bus != INVALID_HANDLE_VALUE) break;
    }
    SetupDiDestroyDeviceInfoList(set);
    if (bus == INVALID_HANDLE_VALUE) {
        /* No interfaces means the driver is absent; an interface we could not
         * open is a different problem. */
        if (!saw_interface)
            set_err(err, errcap,
                    "vigem: ViGEmBus not found; install it from "
                    "https://github.com/nefarius/ViGEmBus/releases (see docs/windows.md)");
        else
            set_err(err, errcap, "vigem: cannot open the ViGEmBus device (win32 error %lu)",
                    open_err);
        return INVALID_HANDLE_VALUE;
    }

    vigem_version_t version;
    memset(&version, 0, sizeof(version));
    version.Size = (ULONG)sizeof(version);
    version.Version = VIGEM_COMMON_VERSION;
    if (vigem_ioctl(bus, IOCTL_VIGEM_CHECK_VERSION, &version,
                    (DWORD)sizeof(version)) != 0) {
        DWORD version_err = GetLastError();
        CloseHandle(bus);
        set_err(err, errcap,
                "vigem: bus version check failed (win32 error %lu; update ViGEmBus)",
                version_err);
        return INVALID_HANDLE_VALUE;
    }
    return bus;
}

/* The bus picks the slot, so scan serials until one plugs in, like the
 * reference client does. */
static int vigem_plugin(vigem_ctx_t *ctx, char *err, size_t errcap) {
    for (ULONG serial = 1; serial <= (ULONG)USHRT_MAX; serial++) {
        vigem_plugin_t plugin;
        memset(&plugin, 0, sizeof(plugin));
        plugin.Size = (ULONG)sizeof(plugin);
        plugin.SerialNo = serial;
        plugin.TargetType = 0; /* Xbox360Wired */
        plugin.VendorId = 0x045E;
        plugin.ProductId = 0x028E;
        if (vigem_ioctl(ctx->bus, IOCTL_VIGEM_PLUGIN_TARGET, &plugin,
                        (DWORD)sizeof(plugin)) != 0) {
            DWORD plugin_err = GetLastError();
            /* 87 means another handle owns the serial; try the next slot.
             * Anything else is a bus problem, not a slot conflict. */
            if (plugin_err == ERROR_INVALID_PARAMETER) continue;
            set_err(err, errcap, "vigem: plugin failed (win32 error %lu)", plugin_err);
            return -1;
        }

        vigem_wait_t wait;
        memset(&wait, 0, sizeof(wait));
        wait.Size = (ULONG)sizeof(wait);
        wait.SerialNo = serial;
        if (vigem_ioctl(ctx->bus, IOCTL_VIGEM_WAIT_READY, &wait,
                        (DWORD)sizeof(wait)) == 0) {
            ctx->serial = serial;
            return 0;
        }
        /* Pre-1.17 drivers lack WAIT_DEVICE_READY; the plugin itself succeeded. */
        if (GetLastError() == ERROR_INVALID_PARAMETER) {
            ctx->serial = serial;
            return 0;
        }
        DWORD ready_err = GetLastError();

        vigem_unplug_t unplug;
        memset(&unplug, 0, sizeof(unplug));
        unplug.Size = (ULONG)sizeof(unplug);
        unplug.SerialNo = serial;
        (void)vigem_ioctl(ctx->bus, IOCTL_VIGEM_UNPLUG_TARGET, &unplug,
                          (DWORD)sizeof(unplug));
        set_err(err, errcap, "vigem: device did not become ready (win32 error %lu)",
                ready_err);
        return -1;
    }
    set_err(err, errcap, "vigem: no free target slot on the bus");
    return -1;
}

/* Keep plugged on failure so close() retries; closing the bus handle also
 * cleans up any target left behind. */
static int vigem_unplug(vigem_ctx_t *ctx) {
    if (!ctx->plugged) return 0;
    vigem_unplug_t unplug;
    memset(&unplug, 0, sizeof(unplug));
    unplug.Size = (ULONG)sizeof(unplug);
    unplug.SerialNo = ctx->serial;
    if (vigem_ioctl(ctx->bus, IOCTL_VIGEM_UNPLUG_TARGET, &unplug,
                    (DWORD)sizeof(unplug)) != 0) {
        /* Pre-1.17 drivers end unplug with the child list's terminal
         * STATUS_NO_MORE_ENTRIES (259) even on success; the target is gone
         * either way. Modern drivers return success, so 259 never lands here. */
        if (GetLastError() != ERROR_NO_MORE_ITEMS) return -1;
    }
    ctx->plugged = 0;
    return 0;
}

static int vigem_submit(vigem_ctx_t *ctx, const padrig_device_t *device) {
    vigem_submit_t submit;
    memset(&submit, 0, sizeof(submit));
    submit.Size = (ULONG)sizeof(submit);
    submit.SerialNo = ctx->serial;
    /* padrig_state_t is isomorphic to XUSB_REPORT, Y-up included. */
    submit.Report.Buttons = device->state.buttons;
    submit.Report.LeftTrigger = device->state.left_trigger;
    submit.Report.RightTrigger = device->state.right_trigger;
    submit.Report.ThumbLX = device->state.left_x;
    submit.Report.ThumbLY = device->state.left_y;
    submit.Report.ThumbRX = device->state.right_x;
    submit.Report.ThumbRY = device->state.right_y;
    /* The bus only takes a report while xusb.sys has an interrupt read
     * pending; back-to-back updates briefly find none (win32 error 259).
     * Reports are full state, so wait for the next read rather than drop one. */
    DWORD submit_err = 0;
    for (int tries = 0; tries < 100; tries++) {
        if (vigem_ioctl(ctx->bus, IOCTL_XUSB_SUBMIT_REPORT, &submit,
                        (DWORD)sizeof(submit)) == 0) {
            return 0;
        }
        submit_err = GetLastError();
        if (submit_err != ERROR_NO_MORE_ITEMS) break;
        Sleep(1);
    }
    fprintf(stderr, "vigem: submit report failed (win32 error %lu)\n", submit_err);
    return -1;
}

static int vigem_connect(void *vctx, double time_s, const padrig_device_t *device) {
    vigem_ctx_t *ctx = (vigem_ctx_t *)vctx;
    (void)time_s;
    if (!ctx || !device) return -1;
    if (!ctx->plugged) {
        char err[256];
        if (vigem_plugin(ctx, err, sizeof(err)) != 0) {
            fprintf(stderr, "%s\n", err);
            return -1;
        }
        ctx->plugged = 1;
    }
    return vigem_submit(ctx, device);
}

static int vigem_disconnect(void *vctx, double time_s, const padrig_device_t *device) {
    vigem_ctx_t *ctx = (vigem_ctx_t *)vctx;
    (void)time_s;
    (void)device;
    if (!ctx) return -1;
    if (vigem_unplug(ctx) != 0) {
        fprintf(stderr, "vigem: unplug failed (win32 error %lu)\n", GetLastError());
        return -1;
    }
    return 0;
}

static int vigem_update(void *vctx, double time_s, const padrig_device_t *device) {
    vigem_ctx_t *ctx = (vigem_ctx_t *)vctx;
    (void)time_s;
    if (!ctx || !device) return -1;
    if (!ctx->plugged) {
        fprintf(stderr, "vigem: device is not connected\n");
        return -1;
    }
    return vigem_submit(ctx, device);
}

static void vigem_close(void *vctx) {
    vigem_ctx_t *ctx = (vigem_ctx_t *)vctx;
    if (!ctx) return;
    (void)vigem_unplug(ctx);
    if (ctx->bus != INVALID_HANDLE_VALUE) CloseHandle(ctx->bus);
    free(ctx);
}

static const padrig_backend_ops_t kVigemOps = {
    vigem_connect, vigem_disconnect, vigem_update, vigem_close
};

padrig_backend_t *padrig_backend_vigem_open(char *err, size_t errcap) {
    HANDLE bus = vigem_open_bus(err, errcap);
    if (bus == INVALID_HANDLE_VALUE) return NULL;
    vigem_ctx_t *ctx = (vigem_ctx_t *)calloc(1, sizeof(*ctx));
    if (!ctx) {
        CloseHandle(bus);
        set_err(err, errcap, "vigem: out of memory");
        return NULL;
    }
    ctx->bus = bus;
    padrig_backend_t *b = padrig_backend_new(&kVigemOps, ctx);
    if (!b) {
        CloseHandle(bus);
        free(ctx);
        set_err(err, errcap, "vigem: out of memory");
    }
    return b;
}

/* Readiness check for `padrig doctor`; opens and closes the bus, no target. */
int padrig_vigem_probe(char *detail, size_t detailcap) {
    char err[320];
    HANDLE bus = vigem_open_bus(err, sizeof(err));
    if (bus == INVALID_HANDLE_VALUE) {
        const char *why = err;
        if (strncmp(why, "vigem: ", 7) == 0) why += 7;
        set_err(detail, detailcap, "%s", why);
        return -1;
    }
    CloseHandle(bus);
    set_err(detail, detailcap, "ViGEmBus ready");
    return 0;
}

#endif /* _WIN32 */
