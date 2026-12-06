/* backend_null.c — discards every event. */
#define _POSIX_C_SOURCE 200809L
#include "padrig/backend.h"

#include <stdlib.h>

static int null_event(void *ctx, double time_s, const padrig_device_t *device) {
    (void)ctx; (void)time_s; (void)device;
    return 0;
}

static void null_close(void *ctx) { (void)ctx; }

static const padrig_backend_ops_t kNullOps = {
    null_event, /* on_connect */
    null_event, /* on_disconnect */
    null_event, /* on_update */
    null_close
};

padrig_backend_t *padrig_backend_null_open(char *err, size_t errcap) {
    (void)err; (void)errcap;
    return padrig_backend_new(&kNullOps, NULL);
}
