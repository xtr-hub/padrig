/* backend_ojd.h — internal helpers shared by the OJD backend and its unit tests. */
#ifndef VPAD_BACKEND_OJD_H
#define VPAD_BACKEND_OJD_H

#include "vpad/gamepad.h"

#include <stddef.h>
#include <stdint.h>

/* SHA-256 of a buffer. */
void vpad_ojd_sha256(const uint8_t *data, size_t len, uint8_t out[32]);

/* HMAC-SHA256 with a key and message, rendered as 64 lowercase hex digits plus NUL. */
void vpad_ojd_hmac_sha256_hex(const uint8_t *key, size_t key_len, const uint8_t *msg,
                              size_t msg_len, char out_hex[65]);

/* Format one OJD endpoint Frame line (without the trailing newline).
 * Returns bytes written, or -1 when the buffer is too small. */
int vpad_ojd_format_frame(const vpad_device_t *device, char *buf, size_t cap);

#endif /* VPAD_BACKEND_OJD_H */
