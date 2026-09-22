#include "backend_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const vpad_backend_info_t kBackends[] = {
    {"dump", "human-readable state trace", "dump[:path]"},
    {"jsonl", "newline-delimited protocol JSON", "jsonl[:path]"},
    {"udp", "send protocol JSON over UDP", "udp:host:port"},
    {"iohid", "experimental macOS IOHIDUserDevice gamepad", "iohid"},
    {"null", "discard all events", "null"}
};

vpad_backend_t *vpad_backend_new(const vpad_backend_ops_t *ops, void *ctx) {
    vpad_backend_t *backend = calloc(1, sizeof(*backend));
    if (!backend) return NULL;
    if (ops) backend->ops = *ops;
    backend->ctx = ctx;
    return backend;
}

void *vpad_backend_context(vpad_backend_t *backend) {
    return backend ? backend->ctx : NULL;
}

int vpad_backend_connect(vpad_backend_t *backend, double time_s, const vpad_device_t *device) {
    if (!backend || !backend->ops.on_connect) return 0;
    return backend->ops.on_connect(backend->ctx, time_s, device);
}

int vpad_backend_disconnect(vpad_backend_t *backend, double time_s, const vpad_device_t *device) {
    if (!backend || !backend->ops.on_disconnect) return 0;
    return backend->ops.on_disconnect(backend->ctx, time_s, device);
}

int vpad_backend_update(vpad_backend_t *backend, double time_s, const vpad_device_t *device) {
    if (!backend || !backend->ops.on_update) return 0;
    return backend->ops.on_update(backend->ctx, time_s, device);
}

void vpad_backend_close(vpad_backend_t *backend) {
    if (!backend) return;
    if (backend->ops.on_close) backend->ops.on_close(backend->ctx);
    free(backend);
}

size_t vpad_backend_count(void) {
    return sizeof(kBackends) / sizeof(kBackends[0]);
}

const vpad_backend_info_t *vpad_backend_info(size_t index) {
    if (index >= vpad_backend_count()) return NULL;
    return &kBackends[index];
}

static int null_callback(void *ctx, double time_s, const vpad_device_t *device) {
    (void)ctx;
    (void)time_s;
    (void)device;
    return 0;
}

vpad_backend_t *vpad_backend_null_open(char *err, size_t errcap) {
    (void)err;
    (void)errcap;
    static const vpad_backend_ops_t ops = {
        null_callback, null_callback, null_callback, NULL
    };
    return vpad_backend_new(&ops, NULL);
}

vpad_backend_t *vpad_backend_open(const char *spec, char *err, size_t errcap) {
    if (!spec || !*spec) {
        if (err && errcap) snprintf(err, errcap, "empty backend spec (try \"dump\")");
        return NULL;
    }

    char name[32];
    const char *arg = NULL;
    const char *colon = strchr(spec, ':');
    size_t name_len = colon ? (size_t)(colon - spec) : strlen(spec);
    if (name_len == 0 || name_len >= sizeof(name)) {
        if (err && errcap) snprintf(err, errcap, "invalid backend name in \"%s\"", spec);
        return NULL;
    }
    memcpy(name, spec, name_len);
    name[name_len] = '\0';
    if (colon) arg = colon + 1;

    if (strcmp(name, "null") == 0) return vpad_backend_null_open(err, errcap);
    if (strcmp(name, "dump") == 0) return vpad_backend_dump_open(arg, err, errcap);
    if (strcmp(name, "jsonl") == 0) return vpad_backend_jsonl_open(arg, err, errcap);
    if (strcmp(name, "udp") == 0) return vpad_backend_udp_open(arg, err, errcap);
    if (strcmp(name, "iohid") == 0) {
        vpad_device_t initial;
        vpad_device_init(&initial, 0);
        return vpad_backend_iohid_open(&initial, err, errcap);
    }

    if (err && errcap) snprintf(err, errcap, "unknown backend \"%s\" (run `vpad backends`)", name);
    return NULL;
}
