#include "vpad/gamepad.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static const uint16_t kButtonBits[VPAD_BUTTON_COUNT] = {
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

static const char *kButtonNames[VPAD_BUTTON_COUNT] = {
    "DPAD_UP", "DPAD_DOWN", "DPAD_LEFT", "DPAD_RIGHT", "START", "BACK",
    "L3", "R3", "LB", "RB", "GUIDE", "A", "B", "X", "Y"
};

void vpad_state_reset(vpad_state_t *state) {
    if (!state) return;
    memset(state, 0, sizeof(*state));
}

void vpad_device_init(vpad_device_t *device, int index) {
    if (!device) return;
    memset(device, 0, sizeof(*device));
    device->index = (index < 0 || index > 3) ? 0 : index;
    vpad_state_reset(&device->state);
}

void vpad_device_connect(vpad_device_t *device, bool connected) {
    if (!device) return;
    device->connected = connected;
    if (!connected) vpad_state_reset(&device->state);
}

uint16_t vpad_button_bit(vpad_button_t button) {
    if (button < 0 || button >= VPAD_BUTTON_COUNT) return 0;
    return kButtonBits[button];
}

const char *vpad_button_name(vpad_button_t button) {
    if (button < 0 || button >= VPAD_BUTTON_COUNT) return "UNKNOWN";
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

bool vpad_button_from_name(const char *name, vpad_button_t *out) {
    if (!name || !out) return false;

    struct alias {
        const char *name;
        vpad_button_t button;
    };
    static const struct alias kAliases[] = {
        {"A", VPAD_BUTTON_A},
        {"B", VPAD_BUTTON_B},
        {"X", VPAD_BUTTON_X},
        {"Y", VPAD_BUTTON_Y},
        {"LB", VPAD_BUTTON_LB},
        {"L1", VPAD_BUTTON_LB},
        {"LEFT_SHOULDER", VPAD_BUTTON_LB},
        {"RB", VPAD_BUTTON_RB},
        {"R1", VPAD_BUTTON_RB},
        {"RIGHT_SHOULDER", VPAD_BUTTON_RB},
        {"BACK", VPAD_BUTTON_BACK},
        {"SELECT", VPAD_BUTTON_BACK},
        {"VIEW", VPAD_BUTTON_BACK},
        {"START", VPAD_BUTTON_START},
        {"MENU", VPAD_BUTTON_START},
        {"GUIDE", VPAD_BUTTON_GUIDE},
        {"HOME", VPAD_BUTTON_GUIDE},
        {"L3", VPAD_BUTTON_L3},
        {"LEFT_STICK", VPAD_BUTTON_L3},
        {"R3", VPAD_BUTTON_R3},
        {"RIGHT_STICK", VPAD_BUTTON_R3},
        {"UP", VPAD_BUTTON_DPAD_UP},
        {"DPAD_UP", VPAD_BUTTON_DPAD_UP},
        {"DOWN", VPAD_BUTTON_DPAD_DOWN},
        {"DPAD_DOWN", VPAD_BUTTON_DPAD_DOWN},
        {"LEFT", VPAD_BUTTON_DPAD_LEFT},
        {"DPAD_LEFT", VPAD_BUTTON_DPAD_LEFT},
        {"RIGHT", VPAD_BUTTON_DPAD_RIGHT},
        {"DPAD_RIGHT", VPAD_BUTTON_DPAD_RIGHT}
    };

    for (size_t i = 0; i < sizeof(kAliases) / sizeof(kAliases[0]); ++i) {
        if (streq_ci(name, kAliases[i].name)) {
            *out = kAliases[i].button;
            return true;
        }
    }
    return false;
}

bool vpad_device_set_button(vpad_device_t *device, vpad_button_t button, bool pressed) {
    if (!device || button < 0 || button >= VPAD_BUTTON_COUNT) return false;
    uint16_t bit = kButtonBits[button];
    if (pressed)
        device->state.buttons = (uint16_t)(device->state.buttons | bit);
    else
        device->state.buttons = (uint16_t)(device->state.buttons & (uint16_t)~bit);
    return true;
}

void vpad_device_set_trigger(vpad_device_t *device, bool right, uint8_t value) {
    if (!device) return;
    if (right)
        device->state.right_trigger = value;
    else
        device->state.left_trigger = value;
}

int16_t vpad_axis_from_unit(double value) {
    if (value < -1.0) value = -1.0;
    if (value > 1.0) value = 1.0;
    double scaled = value < 0.0 ? value * 32768.0 : value * 32767.0;
    /* round half away from zero */
    long v = (long)(scaled >= 0.0 ? scaled + 0.5 : scaled - 0.5);
    if (v < -32768) v = -32768;
    if (v > 32767) v = 32767;
    return (int16_t)v;
}

double vpad_axis_to_unit(int16_t value) {
    return value < 0 ? (double)value / 32768.0 : (double)value / 32767.0;
}

void vpad_device_set_stick(vpad_device_t *device, bool right, double x, double y) {
    if (!device) return;
    int16_t ax = vpad_axis_from_unit(x);
    int16_t ay = vpad_axis_from_unit(y);
    if (right) {
        device->state.right_x = ax;
        device->state.right_y = ay;
    } else {
        device->state.left_x = ax;
        device->state.left_y = ay;
    }
}

void vpad_device_neutral(vpad_device_t *device) {
    if (!device) return;
    vpad_state_reset(&device->state);
}

static int format_checked(size_t cap, int n) {
    if (n < 0 || (size_t)n >= cap) return -1;
    return n;
}

int vpad_device_format_gpd_update(const vpad_device_t *device, char *buf, size_t cap) {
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
    return format_checked(cap, n);
}

int vpad_device_format_gpd_connect(const vpad_device_t *device, char *buf, size_t cap) {
    if (!device || !buf || cap == 0) return -1;
    int n = snprintf(buf, cap, "{\"action\":\"gpd_connect\",\"index\":%d}", device->index);
    return format_checked(cap, n);
}

int vpad_device_format_gpd_disconnect(const vpad_device_t *device, char *buf, size_t cap) {
    if (!device || !buf || cap == 0) return -1;
    int n = snprintf(buf, cap, "{\"action\":\"gpd_disconnect\",\"index\":%d}", device->index);
    return format_checked(cap, n);
}

bool vpad_state_equal(const vpad_state_t *a, const vpad_state_t *b) {
    if (!a || !b) return false;
    return a->buttons == b->buttons && a->left_trigger == b->left_trigger &&
           a->right_trigger == b->right_trigger && a->left_x == b->left_x &&
           a->left_y == b->left_y && a->right_x == b->right_x &&
           a->right_y == b->right_y;
}
