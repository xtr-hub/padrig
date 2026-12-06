/* backend_jsonl.c — newline-delimited wire JSON backend (stdout or file). */
#define _POSIX_C_SOURCE 200809L
#include "padrig/backend.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    FILE *fp;
    int owns;
    int capture;
    char *buf;
    size_t len;
    size_t cap;
    char **out_buf;
    size_t *out_len;
} jsonl_ctx_t;

static int jsonl_write(void *vctx, const char *line, int n) {
    jsonl_ctx_t *ctx = (jsonl_ctx_t *)vctx;
    if (!ctx) return -1;
    if (n < 0) {
        fprintf(stderr, "jsonl: buffer too small\n");
        return -1;
    }
    if (ctx->capture) {
        /* Same bytes the file/stream path writes; only the sink differs. This
         * keeps `padrig expect` honest without a second formatter to drift. */
        size_t need = ctx->len + (size_t)n + 2;
        if (need > ctx->cap) {
            size_t ncap = ctx->cap ? ctx->cap : 256;
            while (ncap < need) ncap *= 2;
            char *grown = realloc(ctx->buf, ncap);
            if (!grown) {
                fprintf(stderr, "jsonl: out of memory\n");
                return -1;
            }
            ctx->buf = grown;
            ctx->cap = ncap;
        }
        if (n > 0) {
            if (!line) return -1;
            memcpy(ctx->buf + ctx->len, line, (size_t)n);
            ctx->len += (size_t)n;
        }
        ctx->buf[ctx->len++] = '\n';
        ctx->buf[ctx->len] = '\0';
        return 0;
    }
    if (!ctx->fp) return -1;
    if (fwrite(line, 1, (size_t)n, ctx->fp) != (size_t)n || fputc('\n', ctx->fp) == EOF) {
        fprintf(stderr, "jsonl: write failed: %s\n", strerror(errno));
        return -1;
    }
    return fflush(ctx->fp) == 0 ? 0 : -1;
}

static int jsonl_connect(void *vctx, double time_s, const padrig_device_t *device) {
    char buf[256];
    (void)time_s;
    if (!device) return -1;
    return jsonl_write(vctx, buf, padrig_device_format_gpd_connect(device, buf, sizeof(buf)));
}

static int jsonl_update(void *vctx, double time_s, const padrig_device_t *device) {
    char buf[512];
    (void)time_s;
    if (!device) return -1;
    return jsonl_write(vctx, buf, padrig_device_format_gpd_update(device, buf, sizeof(buf)));
}

static int jsonl_disconnect(void *vctx, double time_s, const padrig_device_t *device) {
    char buf[256];
    (void)time_s;
    if (!device) return -1;
    return jsonl_write(vctx, buf, padrig_device_format_gpd_disconnect(device, buf, sizeof(buf)));
}

static void jsonl_close(void *vctx) {
    jsonl_ctx_t *ctx = (jsonl_ctx_t *)vctx;
    if (!ctx) return;
    if (ctx->capture) {
        if (ctx->out_buf) *ctx->out_buf = ctx->buf;
        if (ctx->out_len) *ctx->out_len = ctx->len;
    } else if (ctx->fp && ctx->owns) {
        fclose(ctx->fp);
    }
    free(ctx);
}

static const padrig_backend_ops_t kJsonlOps = {
    jsonl_connect, jsonl_disconnect, jsonl_update, jsonl_close
};

padrig_backend_t *padrig_backend_jsonl_open(const char *path, char *err, size_t errcap) {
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
    padrig_backend_t *b = padrig_backend_new(&kJsonlOps, ctx);
    if (!b) {
        if (ctx->owns) fclose(ctx->fp);
        free(ctx);
        if (err && errcap) snprintf(err, errcap, "jsonl: out of memory");
    }
    return b;
}

padrig_backend_t *padrig_backend_jsonl_capture_open(char **out_buf, size_t *out_len,
                                                char *err, size_t errcap) {
    if (!out_buf || !out_len) {
        if (err && errcap) snprintf(err, errcap, "jsonl: capture needs output pointers");
        return NULL;
    }
    *out_buf = NULL;
    *out_len = 0;
    jsonl_ctx_t *ctx = (jsonl_ctx_t *)calloc(1, sizeof(*ctx));
    if (!ctx) {
        if (err && errcap) snprintf(err, errcap, "jsonl: out of memory");
        return NULL;
    }
    ctx->capture = 1;
    ctx->out_buf = out_buf;
    ctx->out_len = out_len;
    padrig_backend_t *b = padrig_backend_new(&kJsonlOps, ctx);
    if (!b) {
        free(ctx);
        if (err && errcap) snprintf(err, errcap, "jsonl: out of memory");
    }
    return b;
}
