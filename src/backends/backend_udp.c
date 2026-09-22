#include "backend_internal.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

typedef struct {
    int fd;
    struct sockaddr_in addr;
    socklen_t addrlen;
} udp_ctx_t;

static int udp_send_json(udp_ctx_t *ctx, const char *json) {
    size_t len = strlen(json);
    char line[520];
    if (len + 1 > sizeof(line)) return -1;
    memcpy(line, json, len);
    line[len] = '\n';
    ssize_t sent = sendto(ctx->fd, line, len + 1, 0, (const struct sockaddr *)&ctx->addr,
                          ctx->addrlen);
    return sent == (ssize_t)(len + 1) ? 0 : -1;
}

static int udp_connect(void *vctx, double time_s, const vpad_device_t *device) {
    (void)time_s;
    udp_ctx_t *ctx = vctx;
    char buf[512];
    if (vpad_device_format_gpd_connect(device, buf, sizeof(buf)) < 0) return -1;
    return udp_send_json(ctx, buf);
}

static int udp_update(void *vctx, double time_s, const vpad_device_t *device) {
    (void)time_s;
    udp_ctx_t *ctx = vctx;
    char buf[512];
    if (vpad_device_format_gpd_update(device, buf, sizeof(buf)) < 0) return -1;
    return udp_send_json(ctx, buf);
}

static int udp_disconnect(void *vctx, double time_s, const vpad_device_t *device) {
    (void)time_s;
    udp_ctx_t *ctx = vctx;
    char buf[512];
    if (vpad_device_format_gpd_disconnect(device, buf, sizeof(buf)) < 0) return -1;
    return udp_send_json(ctx, buf);
}

static void udp_close(void *vctx) {
    udp_ctx_t *ctx = vctx;
    if (!ctx) return;
    if (ctx->fd >= 0) close(ctx->fd);
    free(ctx);
}

vpad_backend_t *vpad_backend_udp_open(const char *target, char *err, size_t errcap) {
    if (!target || !*target) {
        if (err && errcap) snprintf(err, errcap, "udp backend needs host:port, e.g. udp:127.0.0.1:9876");
        return NULL;
    }

    char host[128];
    char service[16];
    const char *colon = strrchr(target, ':');
    if (!colon || colon == target || colon[1] == '\0' || (size_t)(colon - target) >= sizeof(host) ||
        strlen(colon + 1) >= sizeof(service)) {
        if (err && errcap) snprintf(err, errcap, "udp target must be host:port (got \"%s\")", target);
        return NULL;
    }
    memcpy(host, target, (size_t)(colon - target));
    host[colon - target] = '\0';
    snprintf(service, sizeof(service), "%s", colon + 1);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    struct addrinfo *res = NULL;
    int gai = getaddrinfo(host, service, &hints, &res);
    if (gai != 0 || !res) {
        if (err && errcap) snprintf(err, errcap, "cannot resolve udp target %s:%s: %s", host, service,
                                    gai_strerror(gai));
        if (res) freeaddrinfo(res);
        return NULL;
    }

    udp_ctx_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) {
        freeaddrinfo(res);
        if (err && errcap) snprintf(err, errcap, "out of memory");
        return NULL;
    }
    ctx->fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (ctx->fd < 0) {
        if (err && errcap) snprintf(err, errcap, "socket: %s", strerror(errno));
        free(ctx);
        freeaddrinfo(res);
        return NULL;
    }
    memcpy(&ctx->addr, res->ai_addr, sizeof(ctx->addr));
    ctx->addrlen = (socklen_t)res->ai_addrlen;
    freeaddrinfo(res);

    static const vpad_backend_ops_t ops = {udp_connect, udp_disconnect, udp_update, udp_close};
    vpad_backend_t *backend = vpad_backend_new(&ops, ctx);
    if (!backend) {
        udp_close(ctx);
        if (err && errcap) snprintf(err, errcap, "out of memory");
    }
    return backend;
}
