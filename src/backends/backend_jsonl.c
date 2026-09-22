#include "backend_internal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    FILE *out;
    bool owns_file;
} jsonl_ctx_t;

static int emit_line(jsonl_ctx_t *ctx, const vpad_device_t *device, int which) {
    char buf[512];
    int n = -1;
    if (which == 0) n = vpad_device_format_gpd_connect(device, buf, sizeof(buf));
    if (which == 1) n = vpad_device_format_gpd_update(device, buf, sizeof(buf));
    if (which == 2) n = vpad_device_format_gpd_disconnect(device, buf, sizeof(buf));
    if (n < 0) return -1;
    if (fprintf(ctx->out, "%s\n", buf) < 0) return -1;
    fflush(ctx->out);
    return 0;
}

static int jsonl_connect(void *vctx, double time_s, const vpad_device_t *device) {
    (void)time_s;
    return emit_line(vctx, device, 0);
}

static int jsonl_update(void *vctx, double time_s, const vpad_device_t *device) {
    (void)time_s;
    return emit_line(vctx, device, 1);
}

static int jsonl_disconnect(void *vctx, double time_s, const vpad_device_t *device) {
    (void)time_s;
    return emit_line(vctx, device, 2);
}

static void jsonl_close(void *vctx) {
    jsonl_ctx_t *ctx = vctx;
    if (!ctx) return;
    if (ctx->owns_file && ctx->out) fclose(ctx->out);
    free(ctx);
}

vpad_backend_t *vpad_backend_jsonl_open(const char *path, char *err, size_t errcap) {
    jsonl_ctx_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) {
        if (err && errcap) snprintf(err, errcap, "out of memory");
        return NULL;
    }
    if (!path || !*path || strcmp(path, "-") == 0) {
        ctx->out = stdout;
        ctx->owns_file = false;
    } else {
        ctx->out = fopen(path, "w");
        if (!ctx->out) {
            if (err && errcap) snprintf(err, errcap, "cannot open %s: %s", path, strerror(errno));
            free(ctx);
            return NULL;
        }
        ctx->owns_file = true;
    }
    static const vpad_backend_ops_t ops = {jsonl_connect, jsonl_disconnect, jsonl_update,
                                           jsonl_close};
    vpad_backend_t *backend = vpad_backend_new(&ops, ctx);
    if (!backend) {
        jsonl_close(ctx);
        if (err && errcap) snprintf(err, errcap, "out of memory");
    }
    return backend;
}
