#ifndef PADRIG_REMAP_H
#define PADRIG_REMAP_H

#include <stdbool.h>
#include <stddef.h>

#include "padrig/gamepad.h"
#include "padrig/scenario.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * A one-to-one control remapping applied to scenario events before they are
 * sent to a backend.
 *
 * Buttons map among padrig_button_t values; triggers map only between LT and RT.
 * Unspecified controls keep their identity mapping. Because mappings are
 * applied simultaneously, swapping controls requires both directions, for
 * example "A=B,B=A".
 */
typedef struct {
    padrig_button_t buttons[PADRIG_BUTTON_COUNT];
    bool trigger_right[2]; /* [src] is true when that trigger maps to RT; src 0 = LT, 1 = RT */
} padrig_remap_t;

/* Reset to the identity mapping. */
void padrig_remap_init(padrig_remap_t *remap);

/*
 * Parse a comma-separated list of SRC=DST pairs into remap. Button names use
 * padrig_button_from_name() aliases; triggers are "LT" and "RT". The resulting
 * mapping must be a one-to-one permutation (duplicate destinations, including
 * collisions with unmapped identity controls, are rejected). On failure remap
 * is left at identity and a message is written to err (err may be NULL or
 * errcap 0 to discard it).
 */
bool padrig_remap_parse(padrig_remap_t *remap, const char *spec, char *err, size_t errcap);

/*
 * Apply remap in place to a scenario event. Only button and trigger events
 * change; lifecycle, stick and neutral events are untouched. A NULL remap is
 * treated as the identity mapping. Returns false for an invalid event or
 * button value.
 */
bool padrig_remap_apply_event(const padrig_remap_t *remap, padrig_event_t *event);

#ifdef __cplusplus
}
#endif

#endif /* PADRIG_REMAP_H */
