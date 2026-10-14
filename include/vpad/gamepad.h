#ifndef VPAD_GAMEPAD_H
#define VPAD_GAMEPAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Xbox-style button layout mapped onto the XInput button bitmask:
 *
 *   D-pad up/down/left/right : 0x0001 / 0x0002 / 0x0004 / 0x0008
 *   Start / Back             : 0x0010 / 0x0020
 *   L3 / R3                  : 0x0040 / 0x0080
 *   LB / RB                  : 0x0100 / 0x0200
 *   Guide (extension bit)    : 0x0400
 *   A / B / X / Y            : 0x1000 / 0x2000 / 0x4000 / 0x8000
 */
typedef enum {
    VPAD_BUTTON_DPAD_UP = 0,
    VPAD_BUTTON_DPAD_DOWN,
    VPAD_BUTTON_DPAD_LEFT,
    VPAD_BUTTON_DPAD_RIGHT,
    VPAD_BUTTON_START,
    VPAD_BUTTON_BACK,
    VPAD_BUTTON_L3,
    VPAD_BUTTON_R3,
    VPAD_BUTTON_LB,
    VPAD_BUTTON_RB,
    VPAD_BUTTON_GUIDE,
    VPAD_BUTTON_A,
    VPAD_BUTTON_B,
    VPAD_BUTTON_X,
    VPAD_BUTTON_Y,
    VPAD_BUTTON_COUNT
} vpad_button_t;

typedef struct {
    uint16_t buttons;
    uint8_t left_trigger;
    uint8_t right_trigger;
    /* -32768..32767, positive X = right, positive Y = up */
    int16_t left_x;
    int16_t left_y;
    int16_t right_x;
    int16_t right_y;
} vpad_state_t;

typedef struct {
    int index; /* 0..3 */
    bool connected;
    vpad_state_t state;
} vpad_device_t;

void vpad_state_reset(vpad_state_t *state);
void vpad_device_init(vpad_device_t *device, int index);
void vpad_device_connect(vpad_device_t *device, bool connected);

uint16_t vpad_button_bit(vpad_button_t button);
const char *vpad_button_name(vpad_button_t button);
bool vpad_button_from_name(const char *name, vpad_button_t *out);

bool vpad_device_set_button(vpad_device_t *device, vpad_button_t button, bool pressed);
void vpad_device_set_trigger(vpad_device_t *device, bool right, uint8_t value);
void vpad_device_set_stick(vpad_device_t *device, bool right, double x, double y);
void vpad_device_neutral(vpad_device_t *device);

int16_t vpad_axis_from_unit(double value);
double vpad_axis_to_unit(int16_t value);

/* Serialize state into compact JSON buffers. Returns the number of bytes
 * written (excluding the terminator), or -1 on truncation. */
int vpad_device_format_gpd_update(const vpad_device_t *device, char *buf, size_t cap);
int vpad_device_format_gpd_connect(const vpad_device_t *device, char *buf, size_t cap);
int vpad_device_format_gpd_disconnect(const vpad_device_t *device, char *buf, size_t cap);

bool vpad_state_equal(const vpad_state_t *a, const vpad_state_t *b);

#ifdef __cplusplus
}
#endif

#endif /* VPAD_GAMEPAD_H */
