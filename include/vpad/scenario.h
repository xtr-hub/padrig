#ifndef VPAD_SCENARIO_H
#define VPAD_SCENARIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vpad/gamepad.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VPAD_EVENT_CONNECT = 0,
    VPAD_EVENT_DISCONNECT,
    VPAD_EVENT_PRESS,
    VPAD_EVENT_RELEASE,
    VPAD_EVENT_BUTTON, /* absolute state */
    VPAD_EVENT_TRIGGER,
    VPAD_EVENT_STICK,
    VPAD_EVENT_NEUTRAL
} vpad_event_type_t;

typedef struct {
    double time_s;
    vpad_event_type_t type;
    int index;
    vpad_button_t button;
    bool pressed;
    bool right; /* trigger/stick side */
    uint8_t trigger;
    double x;
    double y;
} vpad_event_t;

typedef struct {
    vpad_event_t *events;
    size_t count;
    size_t capacity;
} vpad_scenario_t;

/* Load a JSONL scenario. On failure returns false and writes a message to err. */
bool vpad_scenario_load(const char *path, vpad_scenario_t *out, char *err, size_t errcap);

/* Append a pre-built event (used by tests and the built-in demo). */
bool vpad_scenario_push(vpad_scenario_t *scenario, const vpad_event_t *event);

void vpad_scenario_free(vpad_scenario_t *scenario);

/* Apply an event to a device. Sets *emit_update when the event changes input state. */
void vpad_scenario_apply(const vpad_event_t *event, vpad_device_t *device, bool *emit_update);

/* Format one event as a single canonical scenario JSON object (no newline).
 * Returns the number of bytes written (excluding the NUL terminator), or -1
 * on invalid input or truncation. */
int vpad_event_format_json(const vpad_event_t *event, char *buf, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* VPAD_SCENARIO_H */
