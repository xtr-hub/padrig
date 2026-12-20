#ifndef PADRIG_GAMEPAD_H
#define PADRIG_GAMEPAD_H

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
    PADRIG_BUTTON_DPAD_UP = 0,
    PADRIG_BUTTON_DPAD_DOWN,
    PADRIG_BUTTON_DPAD_LEFT,
    PADRIG_BUTTON_DPAD_RIGHT,
    PADRIG_BUTTON_START,
    PADRIG_BUTTON_BACK,
    PADRIG_BUTTON_L3,
    PADRIG_BUTTON_R3,
    PADRIG_BUTTON_LB,
    PADRIG_BUTTON_RB,
    PADRIG_BUTTON_GUIDE,
    PADRIG_BUTTON_A,
    PADRIG_BUTTON_B,
    PADRIG_BUTTON_X,
    PADRIG_BUTTON_Y,
    PADRIG_BUTTON_COUNT
} padrig_button_t;

typedef struct {
    uint16_t buttons;
    uint8_t left_trigger;
    uint8_t right_trigger;
    /* -32768..32767, positive X = right, positive Y = up */
    int16_t left_x;
    int16_t left_y;
    int16_t right_x;
    int16_t right_y;
} padrig_state_t;

typedef struct {
    int index; /* 0..3 */
    bool connected;
    padrig_state_t state;
} padrig_device_t;

void padrig_state_reset(padrig_state_t *state);
void padrig_device_init(padrig_device_t *device, int index);
void padrig_device_connect(padrig_device_t *device, bool connected);

uint16_t padrig_button_bit(padrig_button_t button);
const char *padrig_button_name(padrig_button_t button);
bool padrig_button_from_name(const char *name, padrig_button_t *out);

bool padrig_device_set_button(padrig_device_t *device, padrig_button_t button, bool pressed);
void padrig_device_set_trigger(padrig_device_t *device, bool right, uint8_t value);
void padrig_device_set_stick(padrig_device_t *device, bool right, double x, double y);
void padrig_device_neutral(padrig_device_t *device);

int16_t padrig_axis_from_unit(double value);
double padrig_axis_to_unit(int16_t value);

/* Serialize state into compact JSON buffers. Returns the number of bytes
 * written (excluding the terminator), or -1 on truncation or invalid arguments;
 * on failure buf[0] is set to '\0' when buf and cap are valid. */
int padrig_device_format_gpd_update(const padrig_device_t *device, char *buf, size_t cap);
int padrig_device_format_gpd_connect(const padrig_device_t *device, char *buf, size_t cap);
int padrig_device_format_gpd_disconnect(const padrig_device_t *device, char *buf, size_t cap);

bool padrig_state_equal(const padrig_state_t *a, const padrig_state_t *b);

#ifdef __cplusplus
}
#endif

#endif /* PADRIG_GAMEPAD_H */
