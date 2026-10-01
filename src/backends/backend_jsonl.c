/* backend_jsonl.c — newline-delimited wire JSON backend (stdout or file). */
#define _POSIX_C_SOURCE 200809L
#include "vpad/backend.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    FILE *fp;
    int owns;
} jsonl_ctx_t;

static int jsonl_write(void *vctx, const char *line, int n) {
    jsonl_ctx_t *ctx = (jsonl_ctx_t *)vctx;
    if (!ctx || !ctx->fp) return -1;
    if (n < 0) {
        fprintf(stderr, "jsonl: buffer too small\n");
        return -1;
    }
    if (fwrite(line, 1, (size_t)n, ctx->fp) != (size_t)n || fputc('\n', ctx->fp) == EOF) {
        fprintf(stderr, "jsonl: write failed: %s\n", strerror(errno));
        return -1;
    }
    return fflush(ctx->fp) == 0 ? 0 : -1;
}

static int jsonl_connect(void *vctx, double time_s, const vpad_device_t *device) {
    char buf[256];
    (void)time_s;
    if (!device) return -1;
    return jsonl_write(vctx, buf, vpad_device_format_gpd_connect(device, buf, sizeof(buf)));
}

static int jsonl_update(void *vctx, double time_s, const vpad_device_t *device) {
    char buf[512];
    (void)time_s;
    if (!device) return -1;
    return jsonl_write(vctx, buf, vpad_device_format_gpd_update(device, buf, sizeof(buf)));
}

static int jsonl_disconnect(void *vctx, double time_s, const vpad_device_t *device) {
    char buf[256];
    (void)time_s;
    if (!device) return -1;
    return jsonl_write(vctx, buf, vpad_device_format_gpd_disconnect(device, buf, sizeof(buf)));
}

static void jsonl_close(void *vctx) {
    jsonl_ctx_t *ctx = (jsonl_ctx_t *)vctx;
    if (!ctx) return;
    if (ctx->fp && ctx->owns) fclose(ctx->fp);
    free(ctx);
}

static const vpad_backend_ops_t kJsonlOps = {
    jsonl_connect, jsonl_disconnect, jsonl_update, jsonl_close
};

vpad_backend_t *vpad_backend_jsonl_open(const char *path, char *err, size_t errcap) {
    jsonl_ctx_t *ctx = (jsonl_ctx_t *)calloc(1, sizeof(*ctx));
    if (!ctx) {
        if (err && errcap) snprintf(err, errcap, "jsonl: out of memory");
        return NULL;
    }
    if (!path || !*path || strcmp(path, "-") == 0) {
        ctx->fp = stdout;
        ctx->owns = 0;
    } else {
        ctx->fp = fopen(path, "w");
        if (!ctx->fp) {
            if (err && errcap)
                snprintf(err, errcap, "jsonl: cannot open \"%s\": %s", path, strerror(errno));
            free(ctx);
            return NULL;
        }
        ctx->owns = 1;
    }
    vpad_backend_t *b = vpad_backend_new(&kJsonlOps, ctx);
    if (!b) {
        if (ctx->owns) fclose(ctx->fp);
        free(ctx);
        if (err && errcap) snprintf(err, errcap, "jsonl: out of memory");
    }
    return b;
}
