/* backend_ojd.h: internal helpers shared by the OJD backend and its unit tests. */
#ifndef PADRIG_BACKEND_OJD_H
#define PADRIG_BACKEND_OJD_H

#include "padrig/gamepad.h"

#include <stddef.h>
#include <stdint.h>

/* SHA-256 of a buffer. */
void padrig_ojd_sha256(const uint8_t *data, size_t len, uint8_t out[32]);

/* HMAC-SHA256 with a key and message, rendered as 64 lowercase hex digits plus NUL. */
void padrig_ojd_hmac_sha256_hex(const uint8_t *key, size_t key_len, const uint8_t *msg,
                              size_t msg_len, char out_hex[65]);

/* Format one OJD endpoint Frame line (without the trailing newline).
 * Returns bytes written, or -1 when the buffer is too small. */
int padrig_ojd_format_frame(const padrig_device_t *device, char *buf, size_t cap);

/* Checks whether the OJD endpoint answers with a Challenge. Returns 0 and writes
 * a short summary to detail when ready; returns -1 with the reason otherwise. */
int padrig_ojd_probe(char *detail, size_t detailcap);

#endif /* PADRIG_BACKEND_OJD_H */
