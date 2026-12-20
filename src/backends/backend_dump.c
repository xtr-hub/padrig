/* backend_dump.c: human-readable trace backend (stdout or file). */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "padrig/backend.h"
#include "../core/padrig_file.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    FILE *fp;
    int owns;
    unsigned updates;
    unsigned edges;
    uint16_t prev_buttons;
} dump_ctx_t;

static unsigned popcount16(uint16_t v) {
    unsigned n = 0;
    while (v) {
        n += (unsigned)(v & 1U);
        v = (uint16_t)(v >> 1);
    }
    return n;
}

static int dump_connect(void *vctx, double time_s, const padrig_device_t *device) {
    dump_ctx_t *ctx = (dump_ctx_t *)vctx;
    if (!ctx || !ctx->fp || !device) return -1;
    ctx->updates = 0;
    ctx->edges = 0;
    ctx->prev_buttons = 0;
    fprintf(ctx->fp, "[%7.3fs] connect index=%d\n", time_s, device->index);
    return fflush(ctx->fp) == 0 ? 0 : -1;
}

static int dump_update(void *vctx, double time_s, const padrig_device_t *device) {
    dump_ctx_t *ctx = (dump_ctx_t *)vctx;
    if (!ctx || !ctx->fp || !device) return -1;
    const padrig_state_t *s = &device->state;
    ctx->updates++;
    ctx->edges += popcount16((uint16_t)(ctx->prev_buttons ^ s->buttons));
    ctx->prev_buttons = s->buttons;
    fprintf(ctx->fp,
            "[%7.3fs] update  index=%d buttons=0x%04x lt=%u rt=%u l=(%d,%d) r=(%d,%d)\n",
            time_s, device->index, (unsigned)s->buttons, (unsigned)s->left_trigger,
            (unsigned)s->right_trigger, (int)s->left_x, (int)s->left_y,
            (int)s->right_x, (int)s->right_y);
    return fflush(ctx->fp) == 0 ? 0 : -1;
}

static int dump_disconnect(void *vctx, double time_s, const padrig_device_t *device) {
    dump_ctx_t *ctx = (dump_ctx_t *)vctx;
    if (!ctx || !ctx->fp || !device) return -1;
    fprintf(ctx->fp, "[%7.3fs] disconnect index=%d (%u updates, %u button edges)\n",
            time_s, device->index, ctx->updates, ctx->edges);
    return fflush(ctx->fp) == 0 ? 0 : -1;
}

static void dump_close(void *vctx) {
    dump_ctx_t *ctx = (dump_ctx_t *)vctx;
    if (!ctx) return;
    if (ctx->fp && ctx->owns) fclose(ctx->fp);
    free(ctx);
}

static const padrig_backend_ops_t kDumpOps = {
    dump_connect, dump_disconnect, dump_update, dump_close
};

padrig_backend_t *padrig_backend_dump_open(const char *path, char *err, size_t errcap) {
    dump_ctx_t *ctx = (dump_ctx_t *)calloc(1, sizeof(*ctx));
    if (!ctx) {
        if (err && errcap) snprintf(err, errcap, "dump: out of memory");
        return NULL;
    }
    if (!path || !*path || strcmp(path, "-") == 0) {
        ctx->fp = stdout;
        ctx->owns = 0;
    } else {
        ctx->fp = padrig_fopen(path, "wb");
        if (!ctx->fp) {
            if (err && errcap)
                snprintf(err, errcap, "dump: cannot open \"%s\": %s", path, strerror(errno));
            free(ctx);
            return NULL;
        }
        ctx->owns = 1;
    }
    padrig_backend_t *b = padrig_backend_new(&kDumpOps, ctx);
    if (!b) {
        if (ctx->owns) fclose(ctx->fp);
        free(ctx);
        if (err && errcap) snprintf(err, errcap, "dump: out of memory");
    }
    return b;
}
