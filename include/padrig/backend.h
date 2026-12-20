#ifndef PADRIG_BACKEND_H
#define PADRIG_BACKEND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "padrig/gamepad.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct padrig_backend padrig_backend_t;

typedef struct {
    int (*on_connect)(void *ctx, double time_s, const padrig_device_t *device);
    int (*on_disconnect)(void *ctx, double time_s, const padrig_device_t *device);
    int (*on_update)(void *ctx, double time_s, const padrig_device_t *device);
    void (*on_close)(void *ctx);
} padrig_backend_ops_t;

typedef struct {
    const char *name;
    const char *summary;
    const char *spec_example;
} padrig_backend_info_t;

/* Create a backend from a spec such as "dump", "jsonl:out.jsonl",
 * "udp:127.0.0.1:9876", "ojd[:profile]", "vigem", "iohid" or "null".
 * err may be NULL or errcap 0 to discard the message. */
padrig_backend_t *padrig_backend_open(const char *spec, char *err, size_t errcap);

/* Dispatch helpers; return 0 on success, non-zero on failure. */
int padrig_backend_connect(padrig_backend_t *backend, double time_s, const padrig_device_t *device);
int padrig_backend_disconnect(padrig_backend_t *backend, double time_s, const padrig_device_t *device);
int padrig_backend_update(padrig_backend_t *backend, double time_s, const padrig_device_t *device);
void padrig_backend_close(padrig_backend_t *backend);

size_t padrig_backend_count(void);
/* Returns entry index of a static table (valid for the process lifetime), or
 * NULL if index >= padrig_backend_count(). */
const padrig_backend_info_t *padrig_backend_info(size_t index);

/* Internal constructors implemented by each backend translation unit. */
padrig_backend_t *padrig_backend_null_open(char *err, size_t errcap);
padrig_backend_t *padrig_backend_dump_open(const char *path, char *err, size_t errcap);
padrig_backend_t *padrig_backend_jsonl_open(const char *path, char *err, size_t errcap);
/* Internal helper for `padrig expect`: captures the same newline-terminated JSONL
 * bytes that backend_jsonl writes. The buffer is transferred to *out_buf when
 * the backend is closed; *out_buf is NULL when no line was written. */
padrig_backend_t *padrig_backend_jsonl_capture_open(char **out_buf, size_t *out_len,
                                                char *err, size_t errcap);
padrig_backend_t *padrig_backend_udp_open(const char *target, char *err, size_t errcap);
padrig_backend_t *padrig_backend_iohid_open(const padrig_device_t *initial, char *err, size_t errcap);
padrig_backend_t *padrig_backend_inject_open(const char *target, char *err, size_t errcap);
padrig_backend_t *padrig_backend_ojd_open(const char *profile, char *err, size_t errcap);
#ifdef _WIN32
padrig_backend_t *padrig_backend_vigem_open(char *err, size_t errcap);
/* Readiness check for `padrig doctor`; returns 0 when the bus answers. */
int padrig_vigem_probe(char *detail, size_t detailcap);
#endif

/* Allocate/free a backend shell. Defined in backend.c. */
padrig_backend_t *padrig_backend_new(const padrig_backend_ops_t *ops, void *ctx);
void *padrig_backend_context(padrig_backend_t *backend);

#ifdef __cplusplus
}
#endif

#endif /* PADRIG_BACKEND_H */
