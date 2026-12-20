/* backend_udp.c: wire JSON datagrams to host:port over UDP. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "padrig/backend.h"
#include "backend_socket.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

typedef struct {
    padrig_socket_t fd;
} udp_ctx_t;

static int udp_send(void *vctx, double time_s, const padrig_device_t *device, int kind) {
    udp_ctx_t *ctx = (udp_ctx_t *)vctx;
    char buf[512];
    char errbuf[64];
    int n;
    (void)time_s;
    if (!ctx || ctx->fd == PADRIG_SOCKET_INVALID || !device) return -1;
    if (kind == 0) n = padrig_device_format_gpd_connect(device, buf, sizeof(buf));
    else if (kind == 1) n = padrig_device_format_gpd_disconnect(device, buf, sizeof(buf));
    else n = padrig_device_format_gpd_update(device, buf, sizeof(buf));
    if (n < 0) {
        fprintf(stderr, "udp: JSON formatting overflow\n");
        return -1;
    }
    for (;;) {
        int sent = (int)send(ctx->fd, buf, n, 0);
        if (sent < 0 && padrig_socket_error() == PADRIG_SOCKET_EINTR) continue;
        if (sent < 0) {
            fprintf(stderr, "udp: send failed: %s\n",
                    padrig_socket_strerror(padrig_socket_error(), errbuf, sizeof(errbuf)));
            return -1;
        }
        if (sent != n) {
            /* Datagrams send whole or fail; a short count has no errno to report. */
            fprintf(stderr, "udp: short send (%d of %d bytes)\n", sent, n);
            return -1;
        }
        return 0;
    }
}

static int udp_connect(void *vctx, double time_s, const padrig_device_t *device) {
    return udp_send(vctx, time_s, device, 0);
}
static int udp_disconnect(void *vctx, double time_s, const padrig_device_t *device) {
    return udp_send(vctx, time_s, device, 1);
}
static int udp_update(void *vctx, double time_s, const padrig_device_t *device) {
    return udp_send(vctx, time_s, device, 2);
}
static void udp_close(void *vctx) {
    udp_ctx_t *ctx = (udp_ctx_t *)vctx;
    if (!ctx) return;
    if (ctx->fd != PADRIG_SOCKET_INVALID) padrig_socket_close(ctx->fd);
    padrig_socket_cleanup();
    free(ctx);
}

static const padrig_backend_ops_t kUdpOps = {
    udp_connect, udp_disconnect, udp_update, udp_close
};

/* Windows gai_strerror can return an empty or localized string; never leave the
 * reason blank. POSIX gai_strerror is already a non-empty English message. */
static const char *udp_gai_strerror(int code) {
#ifdef _WIN32
    switch (code) {
        case EAI_NONAME: return "name or service not known";
        case EAI_AGAIN: return "temporary failure in name resolution";
        case EAI_FAIL: return "non-recoverable failure in name resolution";
        case EAI_FAMILY: return "address family not supported";
        case EAI_SOCKTYPE: return "socket type not supported";
        case EAI_SERVICE: return "service not supported for socket type";
        case EAI_MEMORY: return "memory allocation failure";
        default: {
            const char *s = gai_strerror(code);
            return (s && *s) ? s : "address lookup failed";
        }
    }
#else
    return gai_strerror(code);
#endif
}

padrig_backend_t *padrig_backend_udp_open(const char *target, char *err, size_t errcap) {
    if (!target || !*target) {
        if (err && errcap) snprintf(err, errcap, "udp: missing host:port");
        return NULL;
    }
    char host[256];
    char port[32];
    const char *colon = NULL;
    size_t hostlen = 0;
    if (target[0] == '[') {
        const char *close = strchr(target, ']');
        if (!close || close[1] != ':') {
            if (err && errcap) snprintf(err, errcap, "udp: expected [ipv6]:port, got \"%s\"", target);
            return NULL;
        }
        hostlen = (size_t)(close - (target + 1));
        colon = close + 1;
        if (hostlen == 0 || hostlen >= sizeof(host) || strlen(colon + 1) == 0 ||
            strlen(colon + 1) >= sizeof(port)) {
            if (err && errcap) snprintf(err, errcap, "udp: invalid target \"%s\"", target);
            return NULL;
        }
        memcpy(host, target + 1, hostlen);
        host[hostlen] = '\0';
        snprintf(port, sizeof(port), "%s", colon + 1);
    } else {
        colon = strrchr(target, ':');
        if (!colon || colon == target) {
            if (err && errcap) snprintf(err, errcap, "udp: expected host:port, got \"%s\"", target);
            return NULL;
        }
        hostlen = (size_t)(colon - target);
        if (hostlen >= sizeof(host) || strlen(colon + 1) == 0 || strlen(colon + 1) >= sizeof(port)) {
            if (err && errcap) snprintf(err, errcap, "udp: invalid target \"%s\"", target);
            return NULL;
        }
        memcpy(host, target, hostlen);
        host[hostlen] = '\0';
        snprintf(port, sizeof(port), "%s", colon + 1);
    }

    /* AI_NUMERICSERV silently truncates out-of-range ports on Windows but glibc
     * rejects them; validate here so both platforms agree on 1..65535. */
    unsigned long pnum = 0;
    int port_ok = port[0] != '\0';
    for (const char *pp = port; *pp && port_ok; ++pp) {
        if (*pp < '0' || *pp > '9') { port_ok = 0; break; }
        pnum = pnum * 10 + (unsigned long)(*pp - '0');
        if (pnum > 65535) { port_ok = 0; break; }
    }
    if (!port_ok || pnum < 1) {
        if (err && errcap) snprintf(err, errcap, "udp: invalid port \"%s\" (must be 1..65535)", port);
        return NULL;
    }

    char errbuf[64];
    if (padrig_socket_startup() != 0) {
        if (err && errcap) snprintf(err, errcap, "udp: socket startup failed: %s",
                                    padrig_socket_strerror(padrig_socket_error(), errbuf, sizeof(errbuf)));
        return NULL;
    }
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    hints.ai_flags = AI_NUMERICSERV;
    struct addrinfo *res = NULL;
    int gai = getaddrinfo(host, port, &hints, &res);
    if (gai != 0) {
        if (err && errcap) snprintf(err, errcap, "udp: cannot resolve \"%s:%s\": %s",
                                    host, port, udp_gai_strerror(gai));
        padrig_socket_cleanup();
        return NULL;
    }
    padrig_socket_t fd = PADRIG_SOCKET_INVALID;
    int saved_errno = 0;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd == PADRIG_SOCKET_INVALID) { saved_errno = padrig_socket_error(); continue; }
#ifndef _WIN32
        (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif
        if (connect(fd, ai->ai_addr, (int)ai->ai_addrlen) == 0) break;
        saved_errno = padrig_socket_error();
        padrig_socket_close(fd);
        fd = PADRIG_SOCKET_INVALID;
    }
    freeaddrinfo(res);
    if (fd == PADRIG_SOCKET_INVALID) {
        if (err && errcap) snprintf(err, errcap, "udp: cannot connect \"%s:%s\": %s",
                                    host, port,
                                    padrig_socket_strerror(saved_errno, errbuf, sizeof(errbuf)));
        padrig_socket_cleanup();
        return NULL;
    }
    udp_ctx_t *ctx = (udp_ctx_t *)calloc(1, sizeof(*ctx));
    if (!ctx) {
        padrig_socket_close(fd);
        padrig_socket_cleanup();
        if (err && errcap) snprintf(err, errcap, "udp: out of memory");
        return NULL;
    }
    ctx->fd = fd;
    padrig_backend_t *b = padrig_backend_new(&kUdpOps, ctx);
    if (!b) {
        padrig_socket_close(fd);
        padrig_socket_cleanup();
        free(ctx);
        if (err && errcap) snprintf(err, errcap, "udp: out of memory");
    }
    return b;
}
