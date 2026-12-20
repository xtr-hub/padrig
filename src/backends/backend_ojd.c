/* backend_ojd.c: OpenJoystickDriver endpoint backend.
 * Talks to OJD's local socket (HMAC handshake, FeedRequest, Frame, KeepAlive).
 * Environment: PADRIG_OJD_TOKEN, PADRIG_OJD_TOKEN_FILE, PADRIG_OJD_TOKEN_NAME,
 * PADRIG_OJD_SOCKET.
 * Spec: "ojd" or "ojd:<profile>".
 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1
#endif
#endif
#include "padrig/backend.h"
#include "backend_ojd.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/padrig_locale.h"
#include "../core/padrig_str.h"
#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#endif

#define PADRIG_OJD_API "openjoystickdriver/v1alpha6"
#define PADRIG_OJD_LINE_MAX 4096
#define PADRIG_OJD_TOKEN_FILE_MAX 4096
#define PADRIG_OJD_HANDSHAKE_TIMEOUT_MS 5000
#define PADRIG_OJD_FEED_TIMEOUT_MS 4000
#define PADRIG_OJD_SEND_TIMEOUT_MS 1000
#define PADRIG_OJD_KEEPALIVE_TICKS 5
#define PADRIG_OJD_TICK_MS 100

#ifdef MSG_NOSIGNAL
#define PADRIG_OJD_SEND_FLAGS MSG_NOSIGNAL
#else
#define PADRIG_OJD_SEND_FLAGS 0
#endif

/* SHA-256 and HMAC-SHA256 (FIPS 180-4 / RFC 2104), dependency-free. */

typedef struct {
    uint32_t h[8];
    uint64_t bitlen;
    uint8_t buf[64];
    size_t buflen;
} sha256_state_t;

static const uint32_t kSha256K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u,
    0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu,
    0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu,
    0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
    0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u,
    0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u,
    0xc67178f2u
};

static uint32_t rotr32(uint32_t value, unsigned bits) {
    return (value >> bits) | (value << (32u - bits));
}

static void sha256_transform(sha256_state_t *state, const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) | (uint32_t)block[i * 4 + 3];
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state->h[0], b = state->h[1], c = state->h[2], d = state->h[3];
    uint32_t e = state->h[4], f = state->h[5], g = state->h[6], h = state->h[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + s1 + ch + kSha256K[i] + w[i];
        uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    state->h[0] += a;
    state->h[1] += b;
    state->h[2] += c;
    state->h[3] += d;
    state->h[4] += e;
    state->h[5] += f;
    state->h[6] += g;
    state->h[7] += h;
}

static void sha256_init(sha256_state_t *state) {
    state->h[0] = 0x6a09e667u;
    state->h[1] = 0xbb67ae85u;
    state->h[2] = 0x3c6ef372u;
    state->h[3] = 0xa54ff53au;
    state->h[4] = 0x510e527fu;
    state->h[5] = 0x9b05688cu;
    state->h[6] = 0x1f83d9abu;
    state->h[7] = 0x5be0cd19u;
    state->bitlen = 0;
    state->buflen = 0;
}

static void sha256_update(sha256_state_t *state, const uint8_t *data, size_t len) {
    state->bitlen += (uint64_t)len * 8u;
    size_t i = 0;
    if (state->buflen > 0) {
        while (i < len && state->buflen < 64) state->buf[state->buflen++] = data[i++];
        if (state->buflen == 64) {
            sha256_transform(state, state->buf);
            state->buflen = 0;
        }
    }
    while (i + 64 <= len) {
        sha256_transform(state, data + i);
        i += 64;
    }
    while (i < len) state->buf[state->buflen++] = data[i++];
}

static void sha256_final(sha256_state_t *state, uint8_t out[32]) {
    uint64_t bits = state->bitlen;
    state->buf[state->buflen++] = 0x80u;
    if (state->buflen > 56) {
        while (state->buflen < 64) state->buf[state->buflen++] = 0;
        sha256_transform(state, state->buf);
        state->buflen = 0;
    }
    while (state->buflen < 56) state->buf[state->buflen++] = 0;
    for (int i = 0; i < 8; ++i) state->buf[56 + i] = (uint8_t)(bits >> (56 - 8 * i));
    sha256_transform(state, state->buf);
    for (int i = 0; i < 8; ++i) {
        out[i * 4] = (uint8_t)(state->h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(state->h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(state->h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)state->h[i];
    }
}

static void wipe_bytes(void *ptr, size_t len) {
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    while (len-- > 0) *p++ = 0;
}

void padrig_ojd_sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
    sha256_state_t state;
    sha256_init(&state);
    if (len > 0) sha256_update(&state, data, len);
    sha256_final(&state, out);
    wipe_bytes(&state, sizeof(state)); /* the raw token passes through state.buf */
}

void padrig_ojd_hmac_sha256_hex(const uint8_t *key, size_t key_len, const uint8_t *msg,
                              size_t msg_len, char out_hex[65]) {
    uint8_t block_key[64];
    uint8_t ipad[64];
    uint8_t opad[64];
    uint8_t inner[32];
    uint8_t outer[32];
    sha256_state_t state;
    static const char kHex[] = "0123456789abcdef";

    memset(block_key, 0, sizeof(block_key));
    if (key_len > sizeof(block_key)) {
        padrig_ojd_sha256(key, key_len, block_key);
    } else if (key_len > 0) {
        memcpy(block_key, key, key_len);
    }
    for (size_t i = 0; i < sizeof(block_key); ++i) {
        ipad[i] = (uint8_t)(block_key[i] ^ 0x36u);
        opad[i] = (uint8_t)(block_key[i] ^ 0x5cu);
    }
    sha256_init(&state);
    sha256_update(&state, ipad, sizeof(ipad));
    if (msg_len > 0) sha256_update(&state, msg, msg_len);
    sha256_final(&state, inner);
    sha256_init(&state);
    sha256_update(&state, opad, sizeof(opad));
    sha256_update(&state, inner, sizeof(inner));
    sha256_final(&state, outer);
    for (size_t i = 0; i < sizeof(outer); ++i) {
        out_hex[i * 2] = kHex[outer[i] >> 4];
        out_hex[i * 2 + 1] = kHex[outer[i] & 0x0fu];
    }
    out_hex[64] = '\0';
    wipe_bytes(block_key, sizeof(block_key));
    wipe_bytes(ipad, sizeof(ipad));
    wipe_bytes(opad, sizeof(opad));
    wipe_bytes(inner, sizeof(inner));
    wipe_bytes(outer, sizeof(outer));
    wipe_bytes(&state, sizeof(state));
}

/* Frame serialization. */

/* D-pad directions are a separate field in an OJD Frame; the other controls
 * are buttons. The D-pad entries line up with the first four button bits. */
static const char *const kOjdDpadNames[] = {
    "DpadUp",         /* PADRIG_BUTTON_DPAD_UP */
    "DpadDown",       /* PADRIG_BUTTON_DPAD_DOWN */
    "DpadLeft",       /* PADRIG_BUTTON_DPAD_LEFT */
    "DpadRight"       /* PADRIG_BUTTON_DPAD_RIGHT */
};

static const char *const kOjdButtonNames[PADRIG_BUTTON_COUNT] = {
    NULL,             /* PADRIG_BUTTON_DPAD_UP */
    NULL,             /* PADRIG_BUTTON_DPAD_DOWN */
    NULL,             /* PADRIG_BUTTON_DPAD_LEFT */
    NULL,             /* PADRIG_BUTTON_DPAD_RIGHT */
    "Start",          /* PADRIG_BUTTON_START */
    "Back",           /* PADRIG_BUTTON_BACK */
    "LeftStickClick", /* PADRIG_BUTTON_L3 */
    "RightStickClick",/* PADRIG_BUTTON_R3 */
    "LeftShoulder",   /* PADRIG_BUTTON_LB */
    "RightShoulder",  /* PADRIG_BUTTON_RB */
    "Guide",          /* PADRIG_BUTTON_GUIDE */
    "South",          /* PADRIG_BUTTON_A */
    "East",           /* PADRIG_BUTTON_B */
    "West",           /* PADRIG_BUTTON_X */
    "North"           /* PADRIG_BUTTON_Y */
};

static double clean_unit(double value) {
    if (value > 1.0) value = 1.0;
    if (value < -1.0) value = -1.0;
    if (value > -0.00005 && value < 0.00005) value = 0.0;
    return value;
}

static double trigger_unit(uint8_t value) {
    return (double)value / 255.0;
}

static int append_text(char *buf, size_t cap, size_t *used, const char *fmt, ...) {
    if (*used >= cap) return -1;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *used, cap - *used, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap - *used) return -1;
    *used += (size_t)n;
    return 0;
}

int padrig_ojd_format_frame(const padrig_device_t *device, char *buf, size_t cap) {
    if (!device || !buf || cap == 0) return -1;
    const padrig_state_t *s = &device->state;
    size_t used = 0;
    if (append_text(buf, cap, &used,
                    "{\"apiVersion\":\"%s\",\"kind\":\"Frame\",\"buttons\":[", PADRIG_OJD_API) != 0)
        return -1;
    int first = 1;
    for (int i = 0; i < PADRIG_BUTTON_COUNT; ++i) {
        const char *name = kOjdButtonNames[i];
        if (!name) continue;
        padrig_button_t button = (padrig_button_t)i;
        if (!(s->buttons & padrig_button_bit(button))) continue;
        if (append_text(buf, cap, &used, "%s\"%s\"", first ? "" : ",", name) != 0)
            return -1;
        first = 0;
    }
    if (append_text(buf, cap, &used, "],\"dpad\":[") != 0) return -1;
    first = 1;
    for (size_t i = 0; i < sizeof(kOjdDpadNames) / sizeof(kOjdDpadNames[0]); ++i) {
        if (!(s->buttons & padrig_button_bit((padrig_button_t)i))) continue;
        if (append_text(buf, cap, &used, "%s\"%s\"", first ? "" : ",", kOjdDpadNames[i]) != 0)
            return -1;
        first = 0;
    }
    double lx = clean_unit(padrig_axis_to_unit(s->left_x));
    double ly = clean_unit(-padrig_axis_to_unit(s->left_y));
    double rx = clean_unit(padrig_axis_to_unit(s->right_x));
    double ry = clean_unit(-padrig_axis_to_unit(s->right_y));
    double lt = clean_unit(trigger_unit(s->left_trigger));
    double rt = clean_unit(trigger_unit(s->right_trigger));
    padrig_clocale_t loc;
    padrig_clocale_enter(&loc);
    int arc = append_text(buf, cap, &used,
                    "],\"axes\":{\"LeftStickX\":%.4f,\"LeftStickY\":%.4f,"
                    "\"RightStickX\":%.4f,\"RightStickY\":%.4f,"
                    "\"LeftTrigger\":%.4f,\"RightTrigger\":%.4f}}",
                    lx, ly, rx, ry, lt, rt);
    padrig_clocale_leave(&loc);
    if (arc != 0)
        return -1;
    return (int)used;
}

#ifndef _WIN32

/* Minimal JSON field extraction for endpoint control lines. */

/* Structure-aware top-level key scan, same quote/escape/depth state as the
 * scenario parser: a decoy inside a string value (e.g. "message":"{"kind":...")
 * cannot shadow the real key the way a raw strstr + prev-char check would. */
static const char *ojd_find_key(const char *json, const char *key) {
    size_t keylen = strlen(key);
    const char *p = json;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p != '{') return NULL;
    ++p;
    int braces = 1, brackets = 0;
    bool in_str = false, esc = false, expect_key = true, is_key = false;
    const char *key_start = NULL;
    for (; *p; ++p) {
        char c = *p;
        if (in_str) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') {
                in_str = false;
                if (is_key) {
                    is_key = false;
                    if ((size_t)(p - key_start) == keylen &&
                        strncmp(key_start, key, keylen) == 0) {
                        const char *q = p + 1;
                        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') ++q;
                        if (*q != ':') return NULL;
                        ++q;
                        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') ++q;
                        return q;
                    }
                }
            }
            continue;
        }
        if (c == '"') {
            in_str = true;
            if (braces == 1 && brackets == 0 && expect_key) {
                is_key = true;
                key_start = p + 1;
                expect_key = false;
            }
            continue;
        }
        if (c == '{') ++braces;
        else if (c == '}') --braces;
        else if (c == '[') ++brackets;
        else if (c == ']') --brackets;
        else if (c == ',' && braces == 1 && brackets == 0) expect_key = true;
    }
    return NULL;
}

static int json_get_string(const char *json, const char *key, char *out, size_t cap) {
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    const char *q = ojd_find_key(json, key);
    if (!q || *q != '"') return 0;
    ++q;
    size_t len = 0;
    while (*q != '\0' && *q != '"') {
        unsigned char ch = (unsigned char)*q++;
        if (ch == '\\') {
            if (*q == '\0') break;
            char esc = *q++;
            switch (esc) {
                case '"': ch = '"'; break;
                case '\\': ch = '\\'; break;
                case '/': ch = '/'; break;
                case 'b': ch = '\b'; break;
                case 'f': ch = '\f'; break;
                case 'n': ch = '\n'; break;
                case 'r': ch = '\r'; break;
                case 't': ch = '\t'; break;
                default:
                    /* Unknown or \u escapes return -1. */
                    out[0] = '\0';
                    return -1;
            }
        }
        if (len + 1 >= cap) {
            out[0] = '\0';
            return -1;
        }
        out[len++] = (char)ch;
    }
    if (*q != '"') {
        out[0] = '\0';
        return -1;
    }
    out[len] = '\0';
    return 1;
}

static int json_kind_is(const char *line, const char *expected) {
    char kind[64];
    int found = json_get_string(line, "kind", kind, sizeof(kind));
    return found == 1 && strcmp(kind, expected) == 0;
}

static void status_summary(const char *line, char *out, size_t cap) {
    char code[32];
    char message[192];
    code[0] = '\0';
    message[0] = '\0';
    (void)json_get_string(line, "code", code, sizeof(code));
    (void)json_get_string(line, "message", message, sizeof(message));
    /* The endpoint controls these strings; escape before echoing to a terminal. */
    char sc[128], sm[768];
    padrig_escape(code, sc, sizeof(sc));
    padrig_escape(message, sm, sizeof(sm));
    if (sc[0] && sm[0]) {
        snprintf(out, cap, "%s: %s", sc, sm);
    } else if (sc[0]) {
        snprintf(out, cap, "%s", sc);
    } else if (sm[0]) {
        snprintf(out, cap, "%s", sm);
    } else {
        padrig_escape(line, sm, sizeof(sm));
        snprintf(out, cap, "%s", sm);
    }
}

/* Backend state and socket helpers. */

typedef struct {
    char socket_path[256];
    char profile[32];
    char token_name[65];
    uint8_t token_key[32];
    int fd;
    pthread_t keepalive;
    int thread_started; /* dispatch thread only; the keepalive never reads it */
    int stop;
    int thread_failed;
    char fail_note[256];
    /* Host-line assembly shared by every drain, so a line split across
     * polls is still parsed as one. Guarded by lock. */
    char drain_line[PADRIG_OJD_LINE_MAX];
    size_t drain_len;
    int drain_overflow;
    pthread_mutex_t lock;
} ojd_ctx_t;

static void set_err(char *err, size_t errcap, const char *fmt, ...) {
    if (!err || errcap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errcap, fmt, ap);
    va_end(ap);
}

/* Reads a token from a user-owned regular file that group and others cannot
 * access, trims trailing whitespace, hashes it, and wipes the buffer. */
static int ojd_read_token_file(const char *path, uint8_t key[32], char *err, size_t errcap) {
    char buf[PADRIG_OJD_TOKEN_FILE_MAX + 1];
    int fd = open(path, O_RDONLY);
    int rc = -1;
    if (fd < 0) {
        set_err(err, errcap, "ojd: cannot open PADRIG_OJD_TOKEN_FILE \"%s\": %s", path,
                strerror(errno));
        return -1;
    }
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    struct stat st;
    if (fstat(fd, &st) != 0) {
        set_err(err, errcap, "ojd: cannot stat PADRIG_OJD_TOKEN_FILE \"%s\": %s", path,
                strerror(errno));
        goto done;
    }
    if (!S_ISREG(st.st_mode)) {
        set_err(err, errcap, "ojd: PADRIG_OJD_TOKEN_FILE \"%s\" is not a regular file", path);
        goto done;
    }
    if (st.st_uid != geteuid()) {
        set_err(err, errcap, "ojd: PADRIG_OJD_TOKEN_FILE \"%s\" is not owned by the current user",
                path);
        goto done;
    }
    if ((st.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
        set_err(err, errcap,
                "ojd: PADRIG_OJD_TOKEN_FILE \"%s\" is accessible by group or others (chmod 600)",
                path);
        goto done;
    }
    size_t len = 0;
    for (;;) {
        if (len == sizeof(buf) - 1) {
            char extra = 0;
            ssize_t r = read(fd, &extra, 1);
            if (r < 0 && errno == EINTR) continue;
            if (r < 0) {
                set_err(err, errcap, "ojd: cannot read PADRIG_OJD_TOKEN_FILE \"%s\": %s", path,
                        strerror(errno));
                goto done;
            }
            if (r > 0) {
                set_err(err, errcap, "ojd: PADRIG_OJD_TOKEN_FILE \"%s\" is too large", path);
                goto done;
            }
            break;
        }
        ssize_t r = read(fd, buf + len, sizeof(buf) - 1 - len);
        if (r < 0) {
            if (errno == EINTR) continue;
            set_err(err, errcap, "ojd: cannot read PADRIG_OJD_TOKEN_FILE \"%s\": %s", path,
                    strerror(errno));
            goto done;
        }
        if (r == 0) break;
        len += (size_t)r;
    }
    if (memchr(buf, '\0', len) != NULL) {
        set_err(err, errcap, "ojd: PADRIG_OJD_TOKEN_FILE \"%s\" contains a NUL byte", path);
        goto done;
    }
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' ' ||
                       buf[len - 1] == '\t')) {
        len--;
    }
    if (len == 0) {
        set_err(err, errcap, "ojd: PADRIG_OJD_TOKEN_FILE \"%s\" is empty", path);
        goto done;
    }
    padrig_ojd_sha256((const uint8_t *)buf, len, key);
    rc = 0;
done:
    wipe_bytes(buf, sizeof(buf));
    close(fd);
    return rc;
}

static int64_t monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000L);
}

static int ojd_send_all(int fd, const char *data, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t w = send(fd, data + off, len - off, PADRIG_OJD_SEND_FLAGS);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (w == 0) {
            errno = EPIPE;
            return -1;
        }
        off += (size_t)w;
    }
    return 0;
}

static int ojd_read_line(int fd, char *out, size_t cap, int timeout_ms) {
    int64_t deadline = monotonic_ms() + timeout_ms;
    size_t len = 0;
    for (;;) {
        int64_t remaining = deadline - monotonic_ms();
        if (remaining <= 0) {
            errno = ETIMEDOUT;
            return -1;
        }
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, (int)remaining);
        if (pr < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (pr == 0) {
            errno = ETIMEDOUT;
            return -1;
        }
        if (pfd.revents & POLLNVAL) {
            errno = EBADF;
            return -1;
        }
        char ch = 0;
        ssize_t r = recv(fd, &ch, 1, 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r == 0) {
            errno = ECONNRESET;
            return -1;
        }
        if (ch == '\n') {
            out[len] = '\0';
            if (len > 0 && out[len - 1] == '\r') out[len - 1] = '\0';
            return (int)len;
        }
        if (len + 1 >= cap) {
            errno = EMSGSIZE;
            return -1;
        }
        out[len++] = ch;
    }
}

static int ojd_drain_host_lines(ojd_ctx_t *ctx, int fd);

static void ojd_close_session(ojd_ctx_t *ctx) {
    int fd = -1;
    pthread_mutex_lock(&ctx->lock);
    ctx->stop = 1;
    pthread_mutex_unlock(&ctx->lock);
    if (ctx->thread_started) {
        pthread_join(ctx->keepalive, NULL);
        ctx->thread_started = 0;
    }
    pthread_mutex_lock(&ctx->lock);
    fd = ctx->fd;
    ctx->fd = -1;
    pthread_mutex_unlock(&ctx->lock);
    if (fd >= 0) {
        /* Parse the trailing bytes rather than discard them: a revocation that
         * landed after the keepalive's last tick still ends the feed. The thread
         * is joined, so this drain has no racing writer. Bounded like the rest. */
        pthread_mutex_lock(&ctx->lock);
        for (int rounds = 0; rounds < 16 && ojd_drain_host_lines(ctx, fd) == -1; ++rounds) {}
        pthread_mutex_unlock(&ctx->lock);
        close(fd);
    }
}

/* OJD ends a feed with a Status line whose status is Failure. */
static int ojd_line_is_failure(const char *line) {
    if (!json_kind_is(line, "Status")) return 0;
    char status[32];
    return json_get_string(line, "status", status, sizeof(status)) == 1 &&
           strcmp(status, "Failure") == 0;
}

/* Consumes pending host lines, watching for the Status failure that ends a
 * feed. Call with ctx->lock held. Returns 1 once the feed is over (reason in
 * thread_failed/fail_note), 0 when nothing is pending, -1 when the per-call
 * cap was hit and more data may be waiting. Overlong lines are parsed from
 * their prefix; kind, status and code lead the JSON. */
static int ojd_drain_host_lines(ojd_ctx_t *ctx, int fd) {
    size_t drained = 0;
    while (drained < 64u * 1024u) {
        char scratch[512];
        ssize_t r = recv(fd, scratch, sizeof(scratch), MSG_DONTWAIT);
        if (r > 0) {
            drained += (size_t)r;
            for (ssize_t i = 0; i < r; ++i) {
                char ch = scratch[i];
                if (ch == '\n') {
                    ctx->drain_line[ctx->drain_len] = '\0';
                    if (ctx->drain_len > 0 && ctx->drain_line[ctx->drain_len - 1] == '\r')
                        ctx->drain_line[ctx->drain_len - 1] = '\0';
                    if (ojd_line_is_failure(ctx->drain_line)) {
                        char note[256];
                        status_summary(ctx->drain_line, note, sizeof(note));
                        /* A revocation is the host ending the feed; record it even
                         * while stopping so the final drain cannot drop it. */
                        if (ctx->thread_failed == 0) {
                            ctx->thread_failed = ECONNRESET;
                            snprintf(ctx->fail_note, sizeof(ctx->fail_note), "%s", note);
                        }
                        return 1;
                    }
                    ctx->drain_len = 0;
                    ctx->drain_overflow = 0;
                } else if (!ctx->drain_overflow) {
                    if (ctx->drain_len + 1 < sizeof(ctx->drain_line))
                        ctx->drain_line[ctx->drain_len++] = ch;
                    else ctx->drain_overflow = 1;
                }
            }
            continue;
        }
        if (r == 0) {
            if (!ctx->stop && ctx->thread_failed == 0) ctx->thread_failed = ECONNRESET;
            return 1;
        }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
        if (!ctx->stop && ctx->thread_failed == 0) ctx->thread_failed = errno;
        return 1;
    }
    return -1;
}

static void *ojd_keepalive_main(void *arg) {
    ojd_ctx_t *ctx = (ojd_ctx_t *)arg;
    static const char kKeepAlive[] =
        "{\"apiVersion\":\"" PADRIG_OJD_API "\",\"kind\":\"KeepAlive\"}\n";
    int ticks = 0;
    for (;;) {
        pthread_mutex_lock(&ctx->lock);
        int stop = ctx->stop;
        int fd = ctx->fd;
        int ended = (!stop && fd >= 0) ? ojd_drain_host_lines(ctx, fd) : 0;
        pthread_mutex_unlock(&ctx->lock);
        if (stop || fd < 0 || ended > 0) break;

        struct timespec nap;
        nap.tv_sec = 0;
        nap.tv_nsec = (long)PADRIG_OJD_TICK_MS * 1000000L;
        nanosleep(&nap, NULL);
        if (++ticks < PADRIG_OJD_KEEPALIVE_TICKS) continue;
        ticks = 0;

        pthread_mutex_lock(&ctx->lock);
        if (!ctx->stop && ctx->fd >= 0) {
            if (ojd_send_all(ctx->fd, kKeepAlive, sizeof(kKeepAlive) - 1) != 0) {
                int saved = errno;
                /* A revoked feed explains itself in a Status line right before
                 * the close; read it before blaming the broken pipe. The feed
                 * is dead, so drain until the queue empties or the end shows.
                 * Cap the rounds so a misbehaving peer cannot hold the lock. */
                for (int rounds = 0; rounds < 16 && ojd_drain_host_lines(ctx, ctx->fd) == -1; ++rounds) {}
                if (ctx->thread_failed == 0) ctx->thread_failed = saved;
            }
        }
        int failed = ctx->thread_failed;
        pthread_mutex_unlock(&ctx->lock);
        if (failed != 0) return NULL;
    }
    return NULL;
}

static int ojd_resolve_profile(const char *arg, char *out, size_t cap, char *err, size_t errcap) {
    static const char *const kSpecs[] = {
        "generic", "sdl-compatible", "game-controller-compatible", "in-control-compatible",
        "dual-sense-compatible"
    };
    static const char *const kIds[] = {
        "Generic", "SDLCompatible", "GameControllerCompatible", "InControlCompatible",
        "DualSenseCompatible"
    };
    if (!arg) {
        snprintf(out, cap, "%s", kIds[2]);
        return 0;
    }
    if (!*arg) {
        set_err(err, errcap, "ojd: profile after 'ojd:' is empty");
        return -1;
    }
    for (size_t i = 0; i < sizeof(kSpecs) / sizeof(kSpecs[0]); ++i) {
        if (strcmp(arg, kSpecs[i]) == 0 || strcmp(arg, kIds[i]) == 0) {
            snprintf(out, cap, "%s", kIds[i]);
            return 0;
        }
    }
    set_err(err, errcap,
            "ojd: unknown profile \"%s\" (use generic, sdl-compatible, "
            "game-controller-compatible, in-control-compatible or dual-sense-compatible)",
            arg);
    return -1;
}

static int ojd_valid_token_name(const char *name) {
    size_t len = strlen(name);
    if (len < 1 || len > 64) return 0;
    for (size_t i = 0; i < len; ++i) {
        char c = name[i];
        int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                 c == '.' || c == '_' || c == '-';
        if (!ok) return 0;
    }
    return 1;
}

static int ojd_resolve_socket(ojd_ctx_t *ctx, char *err, size_t errcap) {
    const char *explicit_path = getenv("PADRIG_OJD_SOCKET");
    if (explicit_path && *explicit_path) {
        if (strlen(explicit_path) >= sizeof(ctx->socket_path)) {
            set_err(err, errcap, "ojd: PADRIG_OJD_SOCKET path is too long");
            return -1;
        }
        snprintf(ctx->socket_path, sizeof(ctx->socket_path), "%s", explicit_path);
        return 0;
    }
    const char *tmp = getenv("TMPDIR");
    if (!tmp || !*tmp) tmp = "/tmp";
    size_t len = strlen(tmp);
    int n = snprintf(ctx->socket_path, sizeof(ctx->socket_path), "%s%scom.openjoystickdriver.endpoint.sock",
                     tmp, tmp[len - 1] == '/' ? "" : "/");
    if (n < 0 || (size_t)n >= sizeof(ctx->socket_path)) {
        set_err(err, errcap, "ojd: endpoint socket path is too long (set PADRIG_OJD_SOCKET)");
        return -1;
    }
    return 0;
}

static int ojd_check_socket_path(const char *socket_path, char *err, size_t errcap) {
    struct stat st;
    if (lstat(socket_path, &st) != 0) {
        set_err(err, errcap,
                "ojd: cannot check endpoint socket \"%s\": %s (is the OpenJoystickDriver app "
                "running and `ojd access enable` set?)",
                socket_path, strerror(errno));
        return -1;
    }
    if (!S_ISSOCK(st.st_mode)) {
        set_err(err, errcap, "ojd: endpoint path \"%s\" is not a socket", socket_path);
        return -1;
    }
    if (st.st_uid != geteuid()) {
        set_err(err, errcap, "ojd: endpoint socket \"%s\" is not owned by the current user",
                socket_path);
        return -1;
    }
    return 0;
}

/* Checks that the endpoint socket exists, is owned by this user, and answers
 * with a Challenge line. Returns 0 and fills detail when ready; otherwise
 * returns -1 with the reason in detail. Does not send a Hello or create a device. */
int padrig_ojd_probe(char *detail, size_t detailcap) {
    ojd_ctx_t ctx;
    char err[256];
    char line[PADRIG_OJD_LINE_MAX];
    int fd = -1;
    int rc = -1;

    if (detail && detailcap) detail[0] = '\0';
    memset(&ctx, 0, sizeof(ctx));
    ctx.fd = -1;
    err[0] = '\0';
    if (ojd_resolve_socket(&ctx, err, sizeof(err)) != 0) {
        if (detail && detailcap) snprintf(detail, detailcap, "%s", err);
        return -1;
    }
    if (ojd_check_socket_path(ctx.socket_path, err, sizeof(err)) != 0) {
        if (detail && detailcap) snprintf(detail, detailcap, "%s", err);
        return -1;
    }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(ctx.socket_path) >= sizeof(addr.sun_path)) {
        if (detail && detailcap)
            snprintf(detail, detailcap, "ojd: endpoint socket path is too long for AF_UNIX");
        return -1;
    }
    memcpy(addr.sun_path, ctx.socket_path, strlen(ctx.socket_path) + 1);
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        if (detail && detailcap)
            snprintf(detail, detailcap, "ojd: socket() failed: %s", strerror(errno));
        return -1;
    }
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    if (connect(fd, (struct sockaddr *)&addr, (socklen_t)sizeof(addr)) != 0) {
        if (detail && detailcap)
            snprintf(detail, detailcap, "ojd: cannot connect to endpoint socket \"%s\": %s",
                     ctx.socket_path, strerror(errno));
        close(fd);
        return -1;
    }
    if (ojd_read_line(fd, line, sizeof(line), 1000) < 0) {
        if (detail && detailcap)
            snprintf(detail, detailcap, "ojd: failed to read Challenge: %s", strerror(errno));
        goto done;
    }
    if (!json_kind_is(line, "Challenge")) {
        char note[256];
        status_summary(line, note, sizeof(note));
        if (detail && detailcap) snprintf(detail, detailcap, "ojd: expected Challenge, got: %s", note);
        goto done;
    }
    {
        char version[64];
        version[0] = '\0';
        (void)json_get_string(line, "apiVersion", version, sizeof(version));
        if (detail && detailcap) {
            if (version[0]) {
                /* Endpoint-controlled text: escape control bytes like status_summary. */
                char safe[sizeof(version) * 4 + 1];
                padrig_escape(version, safe, sizeof(safe));
                snprintf(detail, detailcap, "ready at %s (%s)", ctx.socket_path, safe);
            } else {
                snprintf(detail, detailcap, "ready at %s", ctx.socket_path);
            }
        }
    }
    rc = 0;
done:
    if (fd >= 0) close(fd);
    return rc;
}

/* Opens the socket, performs the endpoint handshake and publishes one gamepad.
 * On failure returns -1 with a diagnostic in err. */
static int ojd_open_session(ojd_ctx_t *ctx, char *err, size_t errcap) {
    int fd = -1;
    char line[PADRIG_OJD_LINE_MAX];
    char nonce[512];
    char proof[65];
    char hello[1024];
    char message[640];
    char note[256];
    int rc = -1;

    ojd_close_session(ctx);

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(ctx->socket_path) >= sizeof(addr.sun_path)) {
        set_err(err, errcap, "ojd: endpoint socket path is too long for AF_UNIX");
        return -1;
    }
    memcpy(addr.sun_path, ctx->socket_path, strlen(ctx->socket_path) + 1);

    if (ojd_check_socket_path(ctx->socket_path, err, errcap) != 0) return -1;

    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        set_err(err, errcap, "ojd: socket() failed: %s", strerror(errno));
        return -1;
    }
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
    int one = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, (socklen_t)sizeof(one));
#endif
    struct timeval snd_timeout;
    snd_timeout.tv_sec = PADRIG_OJD_SEND_TIMEOUT_MS / 1000;
    snd_timeout.tv_usec = (PADRIG_OJD_SEND_TIMEOUT_MS % 1000) * 1000;
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &snd_timeout, (socklen_t)sizeof(snd_timeout));
    if (connect(fd, (struct sockaddr *)&addr, (socklen_t)sizeof(addr)) != 0) {
        set_err(err, errcap,
                "ojd: cannot connect to endpoint socket \"%s\": %s (is the OpenJoystickDriver app "
                "running and `ojd access enable` set?)",
                ctx->socket_path, strerror(errno));
        goto done;
    }

    if (ojd_read_line(fd, line, sizeof(line), PADRIG_OJD_HANDSHAKE_TIMEOUT_MS) < 0) {
        set_err(err, errcap, "ojd: failed to read Challenge: %s", strerror(errno));
        goto done;
    }
    if (!json_kind_is(line, "Challenge")) {
        status_summary(line, note, sizeof(note));
        set_err(err, errcap, "ojd: expected Challenge, got: %s", note);
        goto done;
    }
    int found = json_get_string(line, "nonce", nonce, sizeof(nonce));
    if (found != 1 || nonce[0] == '\0') {
        set_err(err, errcap, "ojd: Challenge carried no usable nonce");
        goto done;
    }
    int mn = snprintf(message, sizeof(message), "OpenJoystickDriver endpoint hello 1\n%s\n\n\n",
                      nonce);
    if (mn < 0 || (size_t)mn >= sizeof(message)) {
        set_err(err, errcap, "ojd: nonce is too long");
        goto done;
    }
    padrig_ojd_hmac_sha256_hex(ctx->token_key, sizeof(ctx->token_key),
                             (const uint8_t *)message, (size_t)mn, proof);
    int hn = snprintf(hello, sizeof(hello),
                      "{\"apiVersion\":\"%s\",\"kind\":\"Hello\",\"scopes\":[\"Control\"],"
                      "\"tokenName\":\"%s\",\"proof\":\"%s\"}\n",
                      PADRIG_OJD_API, ctx->token_name, proof);
    wipe_bytes(proof, sizeof(proof));
    wipe_bytes(message, sizeof(message));
    if (hn < 0 || (size_t)hn >= sizeof(hello)) {
        wipe_bytes(hello, sizeof(hello));
        set_err(err, errcap, "ojd: hello message is too long");
        goto done;
    }
    if (ojd_send_all(fd, hello, (size_t)hn) != 0) {
        wipe_bytes(hello, sizeof(hello));
        set_err(err, errcap, "ojd: failed to send Hello: %s", strerror(errno));
        goto done;
    }
    wipe_bytes(hello, sizeof(hello));

    if (ojd_read_line(fd, line, sizeof(line), PADRIG_OJD_HANDSHAKE_TIMEOUT_MS) < 0) {
        set_err(err, errcap, "ojd: failed to read Welcome: %s", strerror(errno));
        goto done;
    }
    if (!json_kind_is(line, "Welcome")) {
        status_summary(line, note, sizeof(note));
        set_err(err, errcap, "ojd: endpoint rejected hello: %s", note);
        goto done;
    }

    char request[256];
    int rn = snprintf(request, sizeof(request),
                      "{\"apiVersion\":\"%s\",\"kind\":\"FeedRequest\",\"as\":\"%s\"}\n",
                      PADRIG_OJD_API, ctx->profile);
    if (rn < 0 || (size_t)rn >= sizeof(request)) {
        set_err(err, errcap, "ojd: FeedRequest is too long");
        goto done;
    }
    if (ojd_send_all(fd, request, (size_t)rn) != 0) {
        set_err(err, errcap, "ojd: failed to send FeedRequest: %s", strerror(errno));
        goto done;
    }
    if (ojd_read_line(fd, line, sizeof(line), PADRIG_OJD_FEED_TIMEOUT_MS) < 0) {
        set_err(err, errcap, "ojd: failed to read FeedSession: %s", strerror(errno));
        goto done;
    }
    if (!json_kind_is(line, "FeedSession")) {
        status_summary(line, note, sizeof(note));
        set_err(err, errcap, "ojd: FeedRequest failed: %s", note);
        goto done;
    }

    pthread_mutex_lock(&ctx->lock);
    ctx->fd = fd;
    ctx->stop = 0;
    ctx->thread_failed = 0;
    ctx->fail_note[0] = '\0';
    ctx->drain_len = 0;
    ctx->drain_overflow = 0;
    pthread_mutex_unlock(&ctx->lock);
    fd = -1; /* owned by ctx now */
    if (pthread_create(&ctx->keepalive, NULL, ojd_keepalive_main, ctx) != 0) {
        set_err(err, errcap, "ojd: cannot start keepalive thread");
        ojd_close_session(ctx);
        goto done;
    }
    ctx->thread_started = 1;
    rc = 0;

done:
    if (fd >= 0) close(fd);
    return rc;
}

static int ojd_send_frame(ojd_ctx_t *ctx, const padrig_device_t *device) {
    char frame[768];
    int n = padrig_ojd_format_frame(device, frame, sizeof(frame));
    if (n < 0) {
        fprintf(stderr, "ojd: frame serialization overflow\n");
        return -1;
    }
    if ((size_t)n + 1 >= sizeof(frame)) {
        fprintf(stderr, "ojd: frame serialization overflow\n");
        return -1;
    }
    frame[n++] = '\n';
    pthread_mutex_lock(&ctx->lock);
    if (ctx->thread_failed != 0) {
        int saved = ctx->thread_failed;
        char note[256];
        snprintf(note, sizeof(note), "%s", ctx->fail_note);
        pthread_mutex_unlock(&ctx->lock);
        if (note[0]) fprintf(stderr, "ojd: endpoint closed the feed: %s\n", note);
        else fprintf(stderr, "ojd: endpoint connection lost: %s\n", strerror(saved));
        return -1;
    }
    if (ctx->fd < 0) {
        pthread_mutex_unlock(&ctx->lock);
        fprintf(stderr, "ojd: backend is not connected (no FeedSession)\n");
        return -1;
    }
    int rc = ojd_send_all(ctx->fd, frame, (size_t)n);
    int saved = errno;
    char note[256];
    note[0] = '\0';
    int failed = 0;
    if (rc != 0) {
        /* Same race as the keepalive send: the host may have revoked the feed
         * and explained why right before closing. Prefer that over EPIPE.
         * Cap the rounds so a misbehaving peer cannot hold the lock. */
        for (int rounds = 0; rounds < 16 && ojd_drain_host_lines(ctx, ctx->fd) == -1; ++rounds) {}
        failed = ctx->thread_failed;
        if (failed != 0) snprintf(note, sizeof(note), "%s", ctx->fail_note);
    }
    pthread_mutex_unlock(&ctx->lock);
    if (rc != 0) {
        if (note[0]) fprintf(stderr, "ojd: endpoint closed the feed: %s\n", note);
        else if (failed != 0) fprintf(stderr, "ojd: endpoint connection lost: %s\n", strerror(failed));
        else fprintf(stderr, "ojd: failed to send frame: %s\n", strerror(saved));
    }
    return rc;
}

static int ojd_connect(void *vctx, double time_s, const padrig_device_t *device) {
    (void)time_s;
    (void)device;
    ojd_ctx_t *ctx = (ojd_ctx_t *)vctx;
    char detail[512];
    detail[0] = '\0';
    if (ojd_open_session(ctx, detail, sizeof(detail)) != 0) {
        if (detail[0]) fprintf(stderr, "%s\n", detail);
        else fprintf(stderr, "ojd: failed to open virtual gamepad\n");
        return -1;
    }
    return 0;
}

static int ojd_update(void *vctx, double time_s, const padrig_device_t *device) {
    (void)time_s;
    ojd_ctx_t *ctx = (ojd_ctx_t *)vctx;
    if (!ctx || !device) return -1;
    return ojd_send_frame(ctx, device);
}

static int ojd_disconnect(void *vctx, double time_s, const padrig_device_t *device) {
    (void)time_s;
    (void)device;
    ojd_ctx_t *ctx = (ojd_ctx_t *)vctx;
    if (!ctx) return 0;
    /* Closing the endpoint connection removes the virtual gamepad and releases inputs. */
    ojd_close_session(ctx);
    /* Snapshot after the join: no thread can write these now, so a revocation
     * that landed in the trailing idle gap is not lost to a racing tick. */
    pthread_mutex_lock(&ctx->lock);
    int failed = ctx->thread_failed;
    char note[256];
    snprintf(note, sizeof(note), "%s", ctx->fail_note);
    pthread_mutex_unlock(&ctx->lock);
    if (failed != 0) {
        if (note[0]) fprintf(stderr, "ojd: endpoint closed the feed: %s\n", note);
        else fprintf(stderr, "ojd: endpoint connection lost: %s\n", strerror(failed));
        return -1;
    }
    return 0;
}

static void ojd_close(void *vctx) {
    ojd_ctx_t *ctx = (ojd_ctx_t *)vctx;
    if (!ctx) return;
    ojd_close_session(ctx);
    pthread_mutex_destroy(&ctx->lock);
    wipe_bytes(ctx, sizeof(*ctx));
    free(ctx);
}

static const padrig_backend_ops_t kOjdOps = {
    ojd_connect, ojd_disconnect, ojd_update, ojd_close
};

padrig_backend_t *padrig_backend_ojd_open(const char *profile_arg, char *err, size_t errcap) {
    ojd_ctx_t *ctx = (ojd_ctx_t *)calloc(1, sizeof(*ctx));
    if (!ctx) {
        set_err(err, errcap, "ojd: out of memory");
        return NULL;
    }
    ctx->fd = -1;

    if (ojd_resolve_profile(profile_arg, ctx->profile, sizeof(ctx->profile), err, errcap) != 0) {
        free(ctx);
        return NULL;
    }
    const char *token_name = getenv("PADRIG_OJD_TOKEN_NAME");
    if (!token_name || !*token_name) token_name = "padrig";
    if (!ojd_valid_token_name(token_name)) {
        set_err(err, errcap,
                "ojd: PADRIG_OJD_TOKEN_NAME must be 1-64 ASCII letters, digits, '.', '_' or '-'");
        free(ctx);
        return NULL;
    }
    snprintf(ctx->token_name, sizeof(ctx->token_name), "%s", token_name);

    const char *token = getenv("PADRIG_OJD_TOKEN");
    const char *token_file = getenv("PADRIG_OJD_TOKEN_FILE");
    if (token && *token) {
        padrig_ojd_sha256((const uint8_t *)token, strlen(token), ctx->token_key);
    } else if (token_file && *token_file) {
        if (ojd_read_token_file(token_file, ctx->token_key, err, errcap) != 0) {
            wipe_bytes(ctx, sizeof(*ctx));
            free(ctx);
            return NULL;
        }
    } else {
        set_err(err, errcap,
                "ojd: neither PADRIG_OJD_TOKEN nor PADRIG_OJD_TOKEN_FILE is set (run `ojd access "
                "grant --token padrig --scope control --force`, then export the token or save it "
                "in a 0600 file and set PADRIG_OJD_TOKEN_FILE)");
        wipe_bytes(ctx, sizeof(*ctx));
        free(ctx);
        return NULL;
    }

    if (ojd_resolve_socket(ctx, err, errcap) != 0) {
        wipe_bytes(ctx, sizeof(*ctx));
        free(ctx);
        return NULL;
    }

    struct sockaddr_un probe_addr;
    if (strlen(ctx->socket_path) >= sizeof(probe_addr.sun_path)) {
        set_err(err, errcap, "ojd: endpoint socket path is too long for AF_UNIX (set PADRIG_OJD_SOCKET)");
        wipe_bytes(ctx, sizeof(*ctx));
        free(ctx);
        return NULL;
    }

    if (pthread_mutex_init(&ctx->lock, NULL) != 0) {
        wipe_bytes(ctx, sizeof(*ctx));
        free(ctx);
        set_err(err, errcap, "ojd: cannot initialize mutex");
        return NULL;
    }

    padrig_backend_t *backend = padrig_backend_new(&kOjdOps, ctx);
    if (!backend) {
        pthread_mutex_destroy(&ctx->lock);
        wipe_bytes(ctx, sizeof(*ctx));
        free(ctx);
        set_err(err, errcap, "ojd: out of memory");
    }
    return backend;
}

#else /* _WIN32 */

/* OpenJoystickDriver is a macOS app, so Windows gets a plain refusal rather
 * than a handshake that can never succeed. Crypto and frame formatting above
 * stay portable for the unit tests. */

int padrig_ojd_probe(char *detail, size_t detailcap) {
    if (detail && detailcap)
        snprintf(detail, detailcap, "ojd is only available on macOS/Linux (OpenJoystickDriver)");
    return -1;
}

padrig_backend_t *padrig_backend_ojd_open(const char *profile_arg, char *err, size_t errcap) {
    (void)profile_arg;
    if (err && errcap)
        snprintf(err, errcap,
                 "ojd backend is only available on macOS/Linux; on Windows use --backend vigem");
    return NULL;
}

#endif /* _WIN32 */
