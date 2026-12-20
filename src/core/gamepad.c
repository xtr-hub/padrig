#include "padrig/gamepad.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const uint16_t kButtonBits[PADRIG_BUTTON_COUNT] = {
    0x0001, /* DPAD_UP */
    0x0002, /* DPAD_DOWN */
    0x0004, /* DPAD_LEFT */
    0x0008, /* DPAD_RIGHT */
    0x0010, /* START */
    0x0020, /* BACK */
    0x0040, /* L3 */
    0x0080, /* R3 */
    0x0100, /* LB */
    0x0200, /* RB */
    0x0400, /* GUIDE (extension bit) */
    0x1000, /* A */
    0x2000, /* B */
    0x4000, /* X */
    0x8000  /* Y */
};

static const char *kButtonNames[PADRIG_BUTTON_COUNT] = {
    "DPAD_UP", "DPAD_DOWN", "DPAD_LEFT", "DPAD_RIGHT", "START", "BACK",
    "L3", "R3", "LB", "RB", "GUIDE", "A", "B", "X", "Y"
};

void padrig_state_reset(padrig_state_t *state) {
    if (!state) return;
    memset(state, 0, sizeof(*state));
}

void padrig_device_init(padrig_device_t *device, int index) {
    if (!device) return;
    memset(device, 0, sizeof(*device));
    device->index = (index < 0 || index > 3) ? 0 : index;
    padrig_state_reset(&device->state);
}

void padrig_device_connect(padrig_device_t *device, bool connected) {
    if (!device) return;
    device->connected = connected;
    if (!connected) padrig_state_reset(&device->state);
}

uint16_t padrig_button_bit(padrig_button_t button) {
    if (button < 0 || button >= PADRIG_BUTTON_COUNT) return 0;
    return kButtonBits[button];
}

const char *padrig_button_name(padrig_button_t button) {
    if (button < 0 || button >= PADRIG_BUTTON_COUNT) return "UNKNOWN";
    return kButtonNames[button];
}

static bool streq_ci(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

bool padrig_button_from_name(const char *name, padrig_button_t *out) {
    if (!name || !out) return false;

    struct alias {
        const char *name;
        padrig_button_t button;
    };
    static const struct alias kAliases[] = {
        {"A", PADRIG_BUTTON_A},
        {"B", PADRIG_BUTTON_B},
        {"X", PADRIG_BUTTON_X},
        {"Y", PADRIG_BUTTON_Y},
        {"LB", PADRIG_BUTTON_LB},
        {"L1", PADRIG_BUTTON_LB},
        {"LEFT_SHOULDER", PADRIG_BUTTON_LB},
        {"RB", PADRIG_BUTTON_RB},
        {"R1", PADRIG_BUTTON_RB},
        {"RIGHT_SHOULDER", PADRIG_BUTTON_RB},
        {"BACK", PADRIG_BUTTON_BACK},
        {"SELECT", PADRIG_BUTTON_BACK},
        {"VIEW", PADRIG_BUTTON_BACK},
        {"START", PADRIG_BUTTON_START},
        {"MENU", PADRIG_BUTTON_START},
        {"GUIDE", PADRIG_BUTTON_GUIDE},
        {"HOME", PADRIG_BUTTON_GUIDE},
        {"L3", PADRIG_BUTTON_L3},
        {"LEFT_STICK", PADRIG_BUTTON_L3},
        {"R3", PADRIG_BUTTON_R3},
        {"RIGHT_STICK", PADRIG_BUTTON_R3},
        {"UP", PADRIG_BUTTON_DPAD_UP},
        {"DPAD_UP", PADRIG_BUTTON_DPAD_UP},
        {"DOWN", PADRIG_BUTTON_DPAD_DOWN},
        {"DPAD_DOWN", PADRIG_BUTTON_DPAD_DOWN},
        {"LEFT", PADRIG_BUTTON_DPAD_LEFT},
        {"DPAD_LEFT", PADRIG_BUTTON_DPAD_LEFT},
        {"RIGHT", PADRIG_BUTTON_DPAD_RIGHT},
        {"DPAD_RIGHT", PADRIG_BUTTON_DPAD_RIGHT}
    };

    for (size_t i = 0; i < sizeof(kAliases) / sizeof(kAliases[0]); ++i) {
        if (streq_ci(name, kAliases[i].name)) {
            *out = kAliases[i].button;
            return true;
        }
    }
    return false;
}

bool padrig_device_set_button(padrig_device_t *device, padrig_button_t button, bool pressed) {
    if (!device || button < 0 || button >= PADRIG_BUTTON_COUNT) return false;
    uint16_t bit = kButtonBits[button];
    if (pressed)
        device->state.buttons = (uint16_t)(device->state.buttons | bit);
    else
        device->state.buttons = (uint16_t)(device->state.buttons & (uint16_t)~bit);
    return true;
}

void padrig_device_set_trigger(padrig_device_t *device, bool right, uint8_t value) {
    if (!device) return;
    if (right)
        device->state.right_trigger = value;
    else
        device->state.left_trigger = value;
}

int16_t padrig_axis_from_unit(double value) {
    if (!isfinite(value)) return 0;
    if (value < -1.0) value = -1.0;
    if (value > 1.0) value = 1.0;
    double scaled = value < 0.0 ? value * 32768.0 : value * 32767.0;
    /* Half away from zero from the exact fractional part: add-then-truncate (and
     * some platform round() implementations) nudge the largest double below 0.5
     * across the boundary because scaled +/- 0.5 rounds to a whole number. */
    long v = (long)scaled;
    double frac = scaled - (double)v;
    if (frac >= 0.5) ++v;
    else if (frac <= -0.5) --v;
    if (v < -32768) v = -32768;
    if (v > 32767) v = 32767;
    return (int16_t)v;
}

double padrig_axis_to_unit(int16_t value) {
    return value < 0 ? (double)value / 32768.0 : (double)value / 32767.0;
}

void padrig_device_set_stick(padrig_device_t *device, bool right, double x, double y) {
    if (!device) return;
    int16_t ax = padrig_axis_from_unit(x);
    int16_t ay = padrig_axis_from_unit(y);
    if (right) {
        device->state.right_x = ax;
        device->state.right_y = ay;
    } else {
        device->state.left_x = ax;
        device->state.left_y = ay;
    }
}

void padrig_device_neutral(padrig_device_t *device) {
    if (!device) return;
    padrig_state_reset(&device->state);
}

static int format_checked(char *buf, size_t cap, int n) {
    if (n < 0 || (size_t)n >= cap) {
        if (buf && cap > 0) buf[0] = '\0';
        return -1;
    }
    return n;
}

int padrig_device_format_gpd_update(const padrig_device_t *device, char *buf, size_t cap) {
    if (!device || !buf || cap == 0) return -1;
    int n = snprintf(buf, cap,
                     "{\"action\":\"gpd_update\",\"index\":%d,\"buttons\":%u,"
                     "\"left_trigger\":%u,\"right_trigger\":%u,"
                     "\"left_thumb_x\":%d,\"left_thumb_y\":%d,"
                     "\"right_thumb_x\":%d,\"right_thumb_y\":%d}",
                     device->index, (unsigned)device->state.buttons,
                     (unsigned)device->state.left_trigger,
                     (unsigned)device->state.right_trigger,
                     (int)device->state.left_x, (int)device->state.left_y,
                     (int)device->state.right_x, (int)device->state.right_y);
    return format_checked(buf, cap, n);
}

int padrig_device_format_gpd_connect(const padrig_device_t *device, char *buf, size_t cap) {
    if (!device || !buf || cap == 0) return -1;
    int n = snprintf(buf, cap, "{\"action\":\"gpd_connect\",\"index\":%d}", device->index);
    return format_checked(buf, cap, n);
}

int padrig_device_format_gpd_disconnect(const padrig_device_t *device, char *buf, size_t cap) {
    if (!device || !buf || cap == 0) return -1;
    int n = snprintf(buf, cap, "{\"action\":\"gpd_disconnect\",\"index\":%d}", device->index);
    return format_checked(buf, cap, n);
}

bool padrig_state_equal(const padrig_state_t *a, const padrig_state_t *b) {
    if (!a || !b) return false;
    return a->buttons == b->buttons && a->left_trigger == b->left_trigger &&
           a->right_trigger == b->right_trigger && a->left_x == b->left_x &&
           a->left_y == b->left_y && a->right_x == b->right_x &&
           a->right_y == b->right_y;
}
