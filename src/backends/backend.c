/* backend.c — backend registry, spec parsing and dispatch helpers. */
#define _POSIX_C_SOURCE 200809L
#include "vpad/backend.h"
#include "backend_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *name;
    const char *summary;
    const char *spec_example;
} backend_entry_t;

static const backend_entry_t kBackends[] = {
    {"null",   "no-op sink (discard all events)",                         "null"},
    {"dump",   "human-readable trace to stdout or a file (dump[:path])",  "dump"},
    {"jsonl",  "wire JSON lines to stdout or a file (jsonl[:path])",      "jsonl"},
    {"udp",    "wire JSON datagrams to host:port (udp:127.0.0.1:9876)",   "udp:127.0.0.1:9876"},
    {"inject", "wire JSON lines to a UNIX stream socket (inject:/path)",  "inject:/tmp/vpad.sock"},
    {"ojd",    "macOS virtual gamepad via OpenJoystickDriver endpoint",   "ojd:game-controller-compatible"},
#if defined(__APPLE__) && defined(VPAD_WITH_IOHID)
    {"iohid",  "experimental virtual HID gamepad via IOHIDUserDevice",    "iohid"},
#else
    {"iohid",  "virtual HID gamepad (macOS only; unavailable here)",      "iohid"},
#endif
};

static void set_err(char *err, size_t errcap, const char *fmt, ...) {
    if (!err || errcap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errcap, fmt, ap);
    va_end(ap);
}

vpad_backend_t *vpad_backend_new(const vpad_backend_ops_t *ops, void *ctx) {
    if (!ops) return NULL;
    vpad_backend_t *b = (vpad_backend_t *)calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->ops = *ops;
    b->ctx = ctx;
    return b;
}

void *vpad_backend_context(vpad_backend_t *backend) {
    return backend ? backend->ctx : NULL;
}

size_t vpad_backend_count(void) {
    return sizeof(kBackends) / sizeof(kBackends[0]);
}

const vpad_backend_info_t *vpad_backend_info(size_t index) {
    static vpad_backend_info_t info;
    if (index >= vpad_backend_count()) return NULL;
    info.name = kBackends[index].name;
    info.summary = kBackends[index].summary;
    info.spec_example = kBackends[index].spec_example;
    return &info;
}

vpad_backend_t *vpad_backend_open(const char *spec, char *err, size_t errcap) {
    if (!spec || !*spec) {
        set_err(err, errcap, "empty backend spec");
        return NULL;
    }
    if (err && errcap) err[0] = '\0';

    const char *colon = strchr(spec, ':');
    size_t namelen = colon ? (size_t)(colon - spec) : strlen(spec);
    const char *arg = colon ? colon + 1 : "";

    if (namelen == 4 && strncmp(spec, "null", 4) == 0) {
        if (colon) {
            set_err(err, errcap, "null backend takes no argument (got \"%s\")", arg);
            return NULL;
        }
        return vpad_backend_null_open(err, errcap);
    }
    if (namelen == 4 && strncmp(spec, "dump", 4) == 0) {
        return vpad_backend_dump_open(colon && *arg ? arg : NULL, err, errcap);
    }
    if (namelen == 5 && strncmp(spec, "jsonl", 5) == 0) {
        return vpad_backend_jsonl_open(colon && *arg ? arg : NULL, err, errcap);
    }
    if (namelen == 3 && strncmp(spec, "udp", 3) == 0) {
        if (!colon || !*arg) {
            set_err(err, errcap, "udp backend needs host:port (e.g. udp:127.0.0.1:9876)");
            return NULL;
        }
        return vpad_backend_udp_open(arg, err, errcap);
    }
    if (namelen == 6 && strncmp(spec, "inject", 6) == 0) {
        const char *target = arg;
        if (strncmp(target, "unix:", 5) == 0) target += 5;
        if (!colon || !*target) {
            set_err(err, errcap, "inject backend needs a UNIX socket path (e.g. inject:/tmp/vpad.sock)");
            return NULL;
        }
        return vpad_backend_inject_open(target, err, errcap);
    }
    if (namelen == 3 && strncmp(spec, "ojd", 3) == 0) {
        if (colon && !*arg) {
            set_err(err, errcap, "ojd backend profile after ':' is empty (try ojd:generic)");
            return NULL;
        }
        return vpad_backend_ojd_open(colon ? arg : NULL, err, errcap);
    }
    if (namelen == 5 && strncmp(spec, "iohid", 5) == 0) {
        vpad_device_t dev;
        vpad_device_init(&dev, 0);
        return vpad_backend_iohid_open(&dev, err, errcap);
    }
    set_err(err, errcap, "unknown backend \"%.*s\" (run 'vpad backends')",
            (int)(namelen > 64 ? 64 : namelen), spec);
    return NULL;
}

int vpad_backend_connect(vpad_backend_t *backend, double time_s, const vpad_device_t *device) {
    if (!backend) return -1;
    if (!backend->ops.on_connect) return 0;
    return backend->ops.on_connect(backend->ctx, time_s, device);
}

int vpad_backend_disconnect(vpad_backend_t *backend, double time_s, const vpad_device_t *device) {
    if (!backend) return -1;
    if (!backend->ops.on_disconnect) return 0;
    return backend->ops.on_disconnect(backend->ctx, time_s, device);
}

int vpad_backend_update(vpad_backend_t *backend, double time_s, const vpad_device_t *device) {
    if (!backend) return -1;
    if (!backend->ops.on_update) return 0;
    return backend->ops.on_update(backend->ctx, time_s, device);
}

void vpad_backend_close(vpad_backend_t *backend) {
    if (!backend) return;
    if (backend->ops.on_close) backend->ops.on_close(backend->ctx);
    free(backend);
}
