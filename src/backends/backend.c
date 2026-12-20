/* backend.c: backend registry, spec parsing and dispatch helpers. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "padrig/backend.h"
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
    {"inject", "wire JSON lines to a UNIX stream socket (inject:/path)",  "inject:/tmp/padrig.sock"},
    {"ojd",    "macOS virtual gamepad via OpenJoystickDriver endpoint",   "ojd:game-controller-compatible"},
#ifdef _WIN32
    {"vigem",  "virtual Xbox 360 pad via the ViGEmBus driver",            "vigem"},
#else
    {"vigem",  "virtual Xbox 360 pad (Windows only; unavailable here)",   "vigem"},
#endif
#if defined(__APPLE__) && defined(PADRIG_WITH_IOHID)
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

padrig_backend_t *padrig_backend_new(const padrig_backend_ops_t *ops, void *ctx) {
    if (!ops) return NULL;
    padrig_backend_t *b = (padrig_backend_t *)calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->ops = *ops;
    b->ctx = ctx;
    return b;
}

void *padrig_backend_context(padrig_backend_t *backend) {
    return backend ? backend->ctx : NULL;
}

size_t padrig_backend_count(void) {
    return sizeof(kBackends) / sizeof(kBackends[0]);
}

const padrig_backend_info_t *padrig_backend_info(size_t index) {
    static padrig_backend_info_t info;
    if (index >= padrig_backend_count()) return NULL;
    info.name = kBackends[index].name;
    info.summary = kBackends[index].summary;
    info.spec_example = kBackends[index].spec_example;
    return &info;
}

padrig_backend_t *padrig_backend_open(const char *spec, char *err, size_t errcap) {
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
        return padrig_backend_null_open(err, errcap);
    }
    if (namelen == 4 && strncmp(spec, "dump", 4) == 0) {
        return padrig_backend_dump_open(colon && *arg ? arg : NULL, err, errcap);
    }
    if (namelen == 5 && strncmp(spec, "jsonl", 5) == 0) {
        return padrig_backend_jsonl_open(colon && *arg ? arg : NULL, err, errcap);
    }
    if (namelen == 3 && strncmp(spec, "udp", 3) == 0) {
        if (!colon || !*arg) {
            set_err(err, errcap, "udp backend needs host:port (e.g. udp:127.0.0.1:9876)");
            return NULL;
        }
        return padrig_backend_udp_open(arg, err, errcap);
    }
    if (namelen == 6 && strncmp(spec, "inject", 6) == 0) {
        const char *target = arg;
        if (strncmp(target, "unix:", 5) == 0) target += 5;
        if (!colon || !*target) {
            set_err(err, errcap, "inject backend needs a UNIX socket path (e.g. inject:/tmp/padrig.sock)");
            return NULL;
        }
        return padrig_backend_inject_open(target, err, errcap);
    }
    if (namelen == 3 && strncmp(spec, "ojd", 3) == 0) {
        if (colon && !*arg) {
            set_err(err, errcap, "ojd backend profile after ':' is empty (try ojd:generic)");
            return NULL;
        }
        return padrig_backend_ojd_open(colon ? arg : NULL, err, errcap);
    }
    if (namelen == 5 && strncmp(spec, "vigem", 5) == 0) {
        if (colon) {
            set_err(err, errcap, "vigem backend takes no argument (got \"%s\")", arg);
            return NULL;
        }
#ifdef _WIN32
        return padrig_backend_vigem_open(err, errcap);
#else
        set_err(err, errcap, "vigem backend is only available on Windows (ViGEmBus)");
        return NULL;
#endif
    }
    if (namelen == 5 && strncmp(spec, "iohid", 5) == 0) {
        if (colon) {
            set_err(err, errcap, "iohid backend takes no argument (got \"%s\")", arg);
            return NULL;
        }
        padrig_device_t dev;
        padrig_device_init(&dev, 0);
        return padrig_backend_iohid_open(&dev, err, errcap);
    }
    if (namelen == 0) {
        set_err(err, errcap, "backend spec \"%s\" is missing a name", spec);
        return NULL;
    }
    size_t shown = strlen(spec) > 96 ? 96 : strlen(spec);
    set_err(err, errcap, "unknown backend \"%.*s\" (run 'padrig backends')",
            (int)shown, spec);
    return NULL;
}

int padrig_backend_connect(padrig_backend_t *backend, double time_s, const padrig_device_t *device) {
    if (!backend) return -1;
    if (!backend->ops.on_connect) return 0;
    return backend->ops.on_connect(backend->ctx, time_s, device);
}

int padrig_backend_disconnect(padrig_backend_t *backend, double time_s, const padrig_device_t *device) {
    if (!backend) return -1;
    if (!backend->ops.on_disconnect) return 0;
    return backend->ops.on_disconnect(backend->ctx, time_s, device);
}

int padrig_backend_update(padrig_backend_t *backend, double time_s, const padrig_device_t *device) {
    if (!backend) return -1;
    if (!backend->ops.on_update) return 0;
    return backend->ops.on_update(backend->ctx, time_s, device);
}

void padrig_backend_close(padrig_backend_t *backend) {
    if (!backend) return;
    if (backend->ops.on_close) backend->ops.on_close(backend->ctx);
    free(backend);
}
