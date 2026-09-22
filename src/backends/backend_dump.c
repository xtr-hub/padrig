#include "backend_internal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    FILE *out;
    bool owns_file;
    vpad_state_t last;
    bool have_last;
} dump_ctx_t;

static void append_button_changes(char *buf, size_t cap, uint16_t before, uint16_t after) {
    size_t used = 0;
    buf[0] = '\0';
    for (int i = 0; i < VPAD_BUTTON_COUNT; ++i) {
        vpad_button_t button = (vpad_button_t)i;
        uint16_t bit = vpad_button_bit(button);
        bool was = (before & bit) != 0;
        bool now = (after & bit) != 0;
        if (was == now) continue;
        int n = snprintf(buf + used, cap > used ? cap - used : 0, "%s%s%c",
                         used ? "," : "", vpad_button_name(button), now ? '+' : '-');
        if (n < 0 || (size_t)n >= (cap > used ? cap - used : 0)) break;
        used += (size_t)n;
    }
}

static int dump_connect(void *ctx, double time_s, const vpad_device_t *device) {
    dump_ctx_t *d = ctx;
    fprintf(d->out, "[%7.3fs] connect    index=%d\n", time_s, device->index);
    memset(&d->last, 0, sizeof(d->last));
    d->have_last = true;
    return 0;
}

static int dump_update(void *ctx, double time_s, const vpad_device_t *device) {
    dump_ctx_t *d = ctx;
    const vpad_state_t *s = &device->state;
    char changes[256];
    changes[0] = '\0';
    if (d->have_last) append_button_changes(changes, sizeof(changes), d->last.buttons, s->buttons);
    fprintf(d->out,
            "[%7.3fs] update     index=%d buttons=0x%04x lt=%u rt=%u l=(%d,%d) r=(%d,%d)",
            time_s, device->index, (unsigned)s->buttons, (unsigned)s->left_trigger,
            (unsigned)s->right_trigger, (int)s->left_x, (int)s->left_y, (int)s->right_x,
            (int)s->right_y);
    if (changes[0]) fprintf(d->out, " changed=%s", changes);
    fputc('\n', d->out);
    d->last = *s;
    d->have_last = true;
    return 0;
}

static int dump_disconnect(void *ctx, double time_s, const vpad_device_t *device) {
    dump_ctx_t *d = ctx;
    fprintf(d->out, "[%7.3fs] disconnect index=%d\n", time_s, device->index);
    memset(&d->last, 0, sizeof(d->last));
    d->have_last = false;
    return 0;
}

static void dump_close(void *ctx) {
    dump_ctx_t *d = ctx;
    if (!d) return;
    if (d->owns_file && d->out) fclose(d->out);
    free(d);
}

vpad_backend_t *vpad_backend_dump_open(const char *path, char *err, size_t errcap) {
    dump_ctx_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) {
        if (err && errcap) snprintf(err, errcap, "out of memory");
        return NULL;
    }
    if (!path || strcmp(path, "-") == 0) {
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
    static const vpad_backend_ops_t ops = {dump_connect, dump_disconnect, dump_update, dump_close};
    vpad_backend_t *backend = vpad_backend_new(&ops, ctx);
    if (!backend) {
        dump_close(ctx);
        if (err && errcap) snprintf(err, errcap, "out of memory");
    }
    return backend;
}
