/* backend_inject.c: wire JSON lines to a UNIX domain stream socket.
 *
 * Intended for local scenario injection into a test harness or an injected
 * process listening on an AF_UNIX SOCK_STREAM socket. One JSON object per line,
 * identical bytes to the jsonl backend. Fails closed with an actionable error. */
#define _POSIX_C_SOURCE 200809L
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1
#endif
#include "padrig/backend.h"

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#ifdef MSG_NOSIGNAL
#define PADRIG_INJECT_SEND_FLAGS MSG_NOSIGNAL
#else
#define PADRIG_INJECT_SEND_FLAGS 0
#endif

typedef struct {
    int fd;
} inject_ctx_t;

static int inject_write(void *vctx, double time_s, const padrig_device_t *device, int kind) {
    inject_ctx_t *ctx = (inject_ctx_t *)vctx;
    char buf[512];
    int n;
    (void)time_s;
    if (!ctx || ctx->fd < 0 || !device) return -1;
    if (kind == 0) n = padrig_device_format_gpd_connect(device, buf, sizeof(buf) - 1);
    else if (kind == 1) n = padrig_device_format_gpd_disconnect(device, buf, sizeof(buf) - 1);
    else n = padrig_device_format_gpd_update(device, buf, sizeof(buf) - 1);
    if (n < 0) {
        fprintf(stderr, "inject: JSON formatting overflow\n");
        return -1;
    }
    buf[n++] = '\n';
    size_t off = 0;
    while (off < (size_t)n) {
        ssize_t w = send(ctx->fd, buf + off, (size_t)n - off, PADRIG_INJECT_SEND_FLAGS);
        if (w < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "inject: write failed: %s\n", strerror(errno));
            return -1;
        }
        if (w == 0) {
            fprintf(stderr, "inject: peer closed connection\n");
            return -1;
        }
        off += (size_t)w;
    }
    return 0;
}

static int inject_connect(void *vctx, double time_s, const padrig_device_t *device) {
    return inject_write(vctx, time_s, device, 0);
}
static int inject_disconnect(void *vctx, double time_s, const padrig_device_t *device) {
    return inject_write(vctx, time_s, device, 1);
}
static int inject_update(void *vctx, double time_s, const padrig_device_t *device) {
    return inject_write(vctx, time_s, device, 2);
}
static void inject_close(void *vctx) {
    inject_ctx_t *ctx = (inject_ctx_t *)vctx;
    if (!ctx) return;
    if (ctx->fd >= 0) close(ctx->fd);
    free(ctx);
}

static const padrig_backend_ops_t kInjectOps = {
    inject_connect, inject_disconnect, inject_update, inject_close
};

padrig_backend_t *padrig_backend_inject_open(const char *target, char *err, size_t errcap) {
    if (!target || !*target) {
        if (err && errcap) snprintf(err, errcap, "inject: missing UNIX socket path");
        return NULL;
    }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    if (strlen(target) >= sizeof(addr.sun_path)) {
        if (err && errcap) snprintf(err, errcap, "inject: socket path too long (max %zu bytes)",
                                    sizeof(addr.sun_path) - 1);
        return NULL;
    }
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", target);

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        if (err && errcap) snprintf(err, errcap, "inject: socket() failed: %s", strerror(errno));
        return NULL;
    }
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
    int one = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, (socklen_t)sizeof(one));
#endif
    if (connect(fd, (struct sockaddr *)&addr, (socklen_t)sizeof(addr)) != 0) {
        int saved = errno;
        close(fd);
        if (err && errcap)
            snprintf(err, errcap, "inject: cannot connect to UNIX socket \"%s\": %s",
                     target, strerror(saved));
        return NULL;
    }
    inject_ctx_t *ctx = (inject_ctx_t *)calloc(1, sizeof(*ctx));
    if (!ctx) {
        close(fd);
        if (err && errcap) snprintf(err, errcap, "inject: out of memory");
        return NULL;
    }
    ctx->fd = fd;
    padrig_backend_t *b = padrig_backend_new(&kInjectOps, ctx);
    if (!b) {
        close(fd);
        free(ctx);
        if (err && errcap) snprintf(err, errcap, "inject: out of memory");
    }
    return b;
}
