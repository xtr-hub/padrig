#ifndef PADRIG_SCENARIO_H
#define PADRIG_SCENARIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "padrig/gamepad.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PADRIG_EVENT_CONNECT = 0,
    PADRIG_EVENT_DISCONNECT,
    PADRIG_EVENT_PRESS,
    PADRIG_EVENT_RELEASE,
    PADRIG_EVENT_BUTTON, /* absolute state */
    PADRIG_EVENT_TRIGGER,
    PADRIG_EVENT_STICK,
    PADRIG_EVENT_NEUTRAL
} padrig_event_type_t;

typedef struct {
    double time_s;
    padrig_event_type_t type;
    int index;
    padrig_button_t button;
    bool pressed;
    bool right; /* trigger/stick side */
    uint8_t trigger;
    double x;
    double y;
} padrig_event_t;

typedef struct {
    padrig_event_t *events;
    size_t count;
    size_t capacity;
} padrig_scenario_t;

/* Load a JSONL scenario. On failure returns false and writes a message to err
 * (err may be NULL or errcap 0 to discard it). out must be zero-initialized or
 * previously freed; it is reset, not merged. */
bool padrig_scenario_load(const char *path, padrig_scenario_t *out, char *err, size_t errcap);

/* Append a pre-built event (used by tests and the built-in demo). */
bool padrig_scenario_push(padrig_scenario_t *scenario, const padrig_event_t *event);

void padrig_scenario_free(padrig_scenario_t *scenario);

/* Apply an event to a device. Sets *emit_update for input events even when
 * the device is disconnected, so callers can see that the event was handled. */
void padrig_scenario_apply(const padrig_event_t *event, padrig_device_t *device, bool *emit_update);

/* Format one event as a single canonical scenario JSON object (no newline).
 * Returns the number of bytes written (excluding the NUL terminator), or -1
 * on invalid input or truncation; on failure buf[0] is set to '\0' when buf and
 * cap are valid. Numbers use the shortest decimal that round-trips, so relabeling
 * an event preserves its timestamp and axis precision. */
int padrig_event_format_json(const padrig_event_t *event, char *buf, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* PADRIG_SCENARIO_H */
