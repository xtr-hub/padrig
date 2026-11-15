#ifndef VPAD_BACKEND_H
#define VPAD_BACKEND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vpad/gamepad.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct vpad_backend vpad_backend_t;

typedef struct {
    int (*on_connect)(void *ctx, double time_s, const vpad_device_t *device);
    int (*on_disconnect)(void *ctx, double time_s, const vpad_device_t *device);
    int (*on_update)(void *ctx, double time_s, const vpad_device_t *device);
    void (*on_close)(void *ctx);
} vpad_backend_ops_t;

typedef struct {
    const char *name;
    const char *summary;
    const char *spec_example;
} vpad_backend_info_t;

/* Create a backend from a spec such as "dump", "jsonl:out.jsonl",
 * "udp:127.0.0.1:9876", "ojd[:profile]", "iohid" or "null". */
vpad_backend_t *vpad_backend_open(const char *spec, char *err, size_t errcap);

/* Dispatch helpers; return 0 on success, non-zero on failure. */
int vpad_backend_connect(vpad_backend_t *backend, double time_s, const vpad_device_t *device);
int vpad_backend_disconnect(vpad_backend_t *backend, double time_s, const vpad_device_t *device);
int vpad_backend_update(vpad_backend_t *backend, double time_s, const vpad_device_t *device);
void vpad_backend_close(vpad_backend_t *backend);

size_t vpad_backend_count(void);
const vpad_backend_info_t *vpad_backend_info(size_t index);

/* Internal constructors implemented by each backend translation unit. */
vpad_backend_t *vpad_backend_null_open(char *err, size_t errcap);
vpad_backend_t *vpad_backend_dump_open(const char *path, char *err, size_t errcap);
vpad_backend_t *vpad_backend_jsonl_open(const char *path, char *err, size_t errcap);
/* Internal helper for `vpad expect`: captures the same newline-terminated JSONL
 * bytes that backend_jsonl writes. The buffer is transferred to *out_buf when
 * the backend is closed; *out_buf is NULL when no line was written. */
vpad_backend_t *vpad_backend_jsonl_capture_open(char **out_buf, size_t *out_len,
                                                char *err, size_t errcap);
vpad_backend_t *vpad_backend_udp_open(const char *target, char *err, size_t errcap);
vpad_backend_t *vpad_backend_iohid_open(const vpad_device_t *initial, char *err, size_t errcap);
vpad_backend_t *vpad_backend_inject_open(const char *target, char *err, size_t errcap);
vpad_backend_t *vpad_backend_ojd_open(const char *profile, char *err, size_t errcap);

/* Allocate/free a backend shell. Defined in backend.c. */
vpad_backend_t *vpad_backend_new(const vpad_backend_ops_t *ops, void *ctx);
void *vpad_backend_context(vpad_backend_t *backend);

#ifdef __cplusplus
}
#endif

#endif /* VPAD_BACKEND_H */
