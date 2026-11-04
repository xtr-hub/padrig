/* test_vpad.c — dependency-free unit tests for vpad core, scenario parser and backends. */
#define _POSIX_C_SOURCE 200809L
#include "vpad/backend.h"
#include "vpad/gamepad.h"
#include "vpad/remap.h"
#include "vpad/scenario.h"
#include "../src/backends/backend_ojd.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond) do { \
    g_checks++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        g_failures++; \
    } \
} while (0)

static void write_all_fd(int fd, const char *s) {
    size_t n = strlen(s);
    size_t off = 0;
    while (off < n) {
        ssize_t w = write(fd, s + off, n - off);
        if (w <= 0) break;
        off += (size_t)w;
    }
}

static int make_temp_with(const char *content, char *path, size_t cap) {
    char tmpl[] = "/tmp/vpad_test_XXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) return -1;
    write_all_fd(fd, content);
    close(fd);
    if (strlen(tmpl) + 1 > cap) return -1;
    memcpy(path, tmpl, strlen(tmpl) + 1);
    return 0;
}

static void test_buttons(void) {
    uint16_t seen = 0;
    for (int i = 0; i < (int)VPAD_BUTTON_COUNT; i++) {
        vpad_button_t b = (vpad_button_t)i;
        uint16_t bit = vpad_button_bit(b);
        CHECK(bit != 0);
        CHECK((seen & bit) == 0);
        seen = (uint16_t)(seen | bit);
        const char *name = vpad_button_name(b);
        CHECK(name && name[0]);
        vpad_button_t out = VPAD_BUTTON_A;
        CHECK(vpad_button_from_name(name, &out));
        CHECK(out == b);
    }
    CHECK(seen == 0xf7ffU); /* 0x0800 is intentionally unassigned; GUIDE=0x0400 */
    vpad_button_t out;
    CHECK(vpad_button_from_name("a", &out) && out == VPAD_BUTTON_A);
    CHECK(vpad_button_from_name("L1", &out) && out == VPAD_BUTTON_LB);
    CHECK(vpad_button_from_name("right_stick", &out) && out == VPAD_BUTTON_R3);
    CHECK(vpad_button_from_name("home", &out) && out == VPAD_BUTTON_GUIDE);
    CHECK(vpad_button_from_name("dpad_up", &out) && out == VPAD_BUTTON_DPAD_UP);
    CHECK(vpad_button_from_name("select", &out) && out == VPAD_BUTTON_BACK);
    CHECK(!vpad_button_from_name("nope", &out));
    CHECK(!vpad_button_from_name(NULL, &out));
    CHECK(vpad_button_bit((vpad_button_t)99) == 0);
    CHECK(strcmp(vpad_button_name((vpad_button_t)99), "UNKNOWN") == 0);
}

static void test_remap(void) {
    vpad_remap_t r;
    char err[256];
    vpad_remap_init(&r);
    for (int i = 0; i < (int)VPAD_BUTTON_COUNT; i++) CHECK(r.buttons[i] == (vpad_button_t)i);
    CHECK(!r.trigger_right[0] && r.trigger_right[1]);

    CHECK(vpad_remap_parse(&r, "A=B,B=A,X=Y,Y=X,LT=RT,RT=LT", err, sizeof(err)));
    CHECK(r.buttons[VPAD_BUTTON_A] == VPAD_BUTTON_B);
    CHECK(r.buttons[VPAD_BUTTON_B] == VPAD_BUTTON_A);
    CHECK(r.buttons[VPAD_BUTTON_X] == VPAD_BUTTON_Y);
    CHECK(r.buttons[VPAD_BUTTON_Y] == VPAD_BUTTON_X);
    CHECK(r.trigger_right[0] && !r.trigger_right[1]);

    vpad_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = VPAD_EVENT_PRESS;
    ev.button = VPAD_BUTTON_A;
    CHECK(vpad_remap_apply_event(&r, &ev) && ev.button == VPAD_BUTTON_B);
    ev.type = VPAD_EVENT_RELEASE;
    ev.button = VPAD_BUTTON_B;
    CHECK(vpad_remap_apply_event(&r, &ev) && ev.button == VPAD_BUTTON_A);
    ev.type = VPAD_EVENT_BUTTON;
    ev.button = VPAD_BUTTON_X;
    ev.pressed = true;
    CHECK(vpad_remap_apply_event(&r, &ev) && ev.button == VPAD_BUTTON_Y && ev.pressed);
    ev.type = VPAD_EVENT_TRIGGER;
    ev.right = false;
    ev.trigger = 128;
    CHECK(vpad_remap_apply_event(&r, &ev) && ev.right && ev.trigger == 128);
    ev.type = VPAD_EVENT_TRIGGER;
    ev.right = true;
    CHECK(vpad_remap_apply_event(&r, &ev) && !ev.right);
    ev.type = VPAD_EVENT_STICK;
    ev.right = false;
    CHECK(vpad_remap_apply_event(&r, &ev) && !ev.right);
    ev.type = VPAD_EVENT_NEUTRAL;
    CHECK(vpad_remap_apply_event(&r, &ev));
    CHECK(vpad_remap_apply_event(NULL, &ev)); /* NULL remap is identity */
    CHECK(!vpad_remap_apply_event(&r, NULL));

    /* Aliases, whitespace, mixed case, and a three-cycle. */
    CHECK(vpad_remap_parse(&r, " l1 = RB , RB = START , START = LB ", err, sizeof(err)));
    CHECK(r.buttons[VPAD_BUTTON_LB] == VPAD_BUTTON_RB);
    CHECK(r.buttons[VPAD_BUTTON_RB] == VPAD_BUTTON_START);
    CHECK(r.buttons[VPAD_BUTTON_START] == VPAD_BUTTON_LB);
    CHECK(vpad_remap_parse(&r, "lt=rt,rt=lt", err, sizeof(err)));
    CHECK(r.trigger_right[0] && !r.trigger_right[1]);
    CHECK(vpad_remap_parse(&r, "A=A,LT=LT", err, sizeof(err))); /* identity is valid */

    CHECK(!vpad_remap_parse(&r, "", err, sizeof(err)));
    CHECK(strstr(err, "empty") != NULL);
    CHECK(!vpad_remap_parse(&r, "A=B", err, sizeof(err)));
    CHECK(strstr(err, "not one-to-one") != NULL);
    CHECK(!vpad_remap_parse(&r, "LT=RT", err, sizeof(err)));
    CHECK(strstr(err, "not one-to-one") != NULL);
    CHECK(!vpad_remap_parse(&r, "A=B,B=X", err, sizeof(err)));
    CHECK(strstr(err, "not one-to-one") != NULL);
    CHECK(!vpad_remap_parse(&r, "A=Z", err, sizeof(err)));
    CHECK(strstr(err, "unknown destination") != NULL);
    CHECK(!vpad_remap_parse(&r, "Q=A", err, sizeof(err)));
    CHECK(strstr(err, "unknown source") != NULL);
    CHECK(!vpad_remap_parse(&r, "A=RT", err, sizeof(err)));
    CHECK(strstr(err, "mapped separately") != NULL);
    CHECK(!vpad_remap_parse(&r, "A=B,A=X", err, sizeof(err)));
    CHECK(strstr(err, "more than once") != NULL);
    CHECK(!vpad_remap_parse(&r, "A=B,B=A,", err, sizeof(err)));
    CHECK(!vpad_remap_parse(&r, "A", err, sizeof(err)));
    CHECK(!vpad_remap_parse(&r, "A==B", err, sizeof(err)));
    /* A failed parse resets to identity. */
    CHECK(r.buttons[VPAD_BUTTON_A] == VPAD_BUTTON_A);
    CHECK(r.buttons[VPAD_BUTTON_B] == VPAD_BUTTON_B);
    CHECK(!r.trigger_right[0] && r.trigger_right[1]);
}

static void test_device_state(void) {
    vpad_device_t dev;
    vpad_device_init(&dev, 7);
    CHECK(dev.index == 0); /* out-of-range clamps to 0 */
    CHECK(!dev.connected);
    vpad_device_init(&dev, 2);
    CHECK(dev.index == 2);
    vpad_device_connect(&dev, true);
    CHECK(dev.connected);
    CHECK(vpad_device_set_button(&dev, VPAD_BUTTON_A, true));
    CHECK(vpad_device_set_button(&dev, VPAD_BUTTON_Y, true));
    CHECK(dev.state.buttons == (0x1000U | 0x8000U));
    CHECK(vpad_device_set_button(&dev, VPAD_BUTTON_A, false));
    CHECK(dev.state.buttons == 0x8000U);
    CHECK(!vpad_device_set_button(&dev, (vpad_button_t)99, true));
    vpad_device_set_trigger(&dev, false, 200);
    vpad_device_set_trigger(&dev, true, 55);
    CHECK(dev.state.left_trigger == 200 && dev.state.right_trigger == 55);
    vpad_device_set_stick(&dev, false, 1.0, -1.0);
    CHECK(dev.state.left_x == 32767 && dev.state.left_y == -32768);
    vpad_device_set_stick(&dev, true, 2.0, -2.0); /* clamped */
    CHECK(dev.state.right_x == 32767 && dev.state.right_y == -32768);
    vpad_device_set_stick(&dev, true, 0.5, -0.5);
    CHECK(dev.state.right_x == 16384 && dev.state.right_y == -16384);
    vpad_device_connect(&dev, false);
    CHECK(!dev.connected);
    CHECK(dev.state.buttons == 0 && dev.state.left_trigger == 0 && dev.state.left_x == 0);
    vpad_device_connect(&dev, true);
    vpad_device_set_button(&dev, VPAD_BUTTON_B, true);
    CHECK(dev.state.buttons == 0x2000U);
    vpad_device_neutral(&dev);
    CHECK(dev.state.buttons == 0);
}

static void test_axis_conversion(void) {
    CHECK(vpad_axis_from_unit(0.0) == 0);
    CHECK(vpad_axis_from_unit(1.0) == 32767);
    CHECK(vpad_axis_from_unit(-1.0) == -32768);
    CHECK(vpad_axis_from_unit(5.0) == 32767);
    CHECK(vpad_axis_from_unit(-5.0) == -32768);
    CHECK(vpad_axis_from_unit(0.5) == 16384);
    CHECK(vpad_axis_from_unit(-0.5) == -16384);
    CHECK(fabs(vpad_axis_to_unit(-32768) + 1.0) < 1e-9);
    CHECK(fabs(vpad_axis_to_unit(32767) - 1.0) < 1e-9);
}

static void test_json(void) {
    vpad_device_t dev;
    vpad_device_init(&dev, 2);
    char buf[256];
    CHECK(vpad_device_format_gpd_connect(&dev, buf, sizeof(buf)) == (int)strlen(buf));
    CHECK(strcmp(buf, "{\"action\":\"gpd_connect\",\"index\":2}") == 0);
    CHECK(vpad_device_format_gpd_disconnect(&dev, buf, sizeof(buf)) == (int)strlen(buf));
    CHECK(strcmp(buf, "{\"action\":\"gpd_disconnect\",\"index\":2}") == 0);
    dev.state.buttons = 0x1000U;
    dev.state.left_trigger = 128;
    dev.state.right_trigger = 255;
    dev.state.left_x = -32768;
    dev.state.left_y = 32767;
    dev.state.right_x = 16384;
    dev.state.right_y = -16384;
    CHECK(vpad_device_format_gpd_update(&dev, buf, sizeof(buf)) == (int)strlen(buf));
    CHECK(strcmp(buf,
                 "{\"action\":\"gpd_update\",\"index\":2,\"buttons\":4096,"
                 "\"left_trigger\":128,\"right_trigger\":255,\"left_thumb_x\":-32768,"
                 "\"left_thumb_y\":32767,\"right_thumb_x\":16384,\"right_thumb_y\":-16384}") == 0);
    char tiny[8];
    CHECK(vpad_device_format_gpd_update(&dev, tiny, sizeof(tiny)) == -1);
    CHECK(vpad_device_format_gpd_connect(NULL, buf, sizeof(buf)) == -1);
    vpad_device_t other = dev;
    CHECK(vpad_state_equal(&dev.state, &other.state));
    other.state.buttons ^= 1U;
    CHECK(!vpad_state_equal(&dev.state, &other.state));
}

static void test_event_format_json(void) {
    char buf[512];
    vpad_event_t ev;
    memset(&ev, 0, sizeof(ev));

    ev.time_s = 0.100;
    ev.type = VPAD_EVENT_CONNECT;
    ev.index = 3;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) == (int)strlen(buf));
    CHECK(strcmp(buf, "{\"t\":0.1,\"op\":\"connect\",\"index\":3}") == 0);

    ev.time_s = 0.200;
    ev.type = VPAD_EVENT_DISCONNECT;
    ev.index = 2;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.2,\"op\":\"disconnect\",\"index\":2}") == 0);

    ev.time_s = 0.300;
    ev.type = VPAD_EVENT_NEUTRAL;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.3,\"op\":\"neutral\"}") == 0);

    ev.time_s = 0.400;
    ev.type = VPAD_EVENT_PRESS;
    ev.button = VPAD_BUTTON_A;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.4,\"op\":\"press\",\"button\":\"A\"}") == 0);

    ev.time_s = 0.500;
    ev.type = VPAD_EVENT_RELEASE;
    ev.button = VPAD_BUTTON_B;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.5,\"op\":\"release\",\"button\":\"B\"}") == 0);

    ev.time_s = 0.600;
    ev.type = VPAD_EVENT_BUTTON;
    ev.button = VPAD_BUTTON_X;
    ev.pressed = false;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.6,\"op\":\"button\",\"button\":\"X\",\"pressed\":false}") == 0);
    ev.pressed = true;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strstr(buf, "\"pressed\":true") != NULL);

    ev.time_s = 0.700;
    ev.type = VPAD_EVENT_TRIGGER;
    ev.right = false;
    ev.trigger = 128;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.7,\"op\":\"trigger\",\"axis\":\"LT\",\"value\":128}") == 0);
    ev.right = true;
    ev.trigger = 255;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.7,\"op\":\"trigger\",\"axis\":\"RT\",\"value\":255}") == 0);

    ev.time_s = 0.800;
    ev.type = VPAD_EVENT_STICK;
    ev.right = false;
    ev.x = 0.75;
    ev.y = -0.25;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.8,\"op\":\"stick\",\"stick\":\"left\",\"x\":0.75,\"y\":-0.25}") == 0);
    ev.right = true;
    ev.x = -1.0;
    ev.y = 1.0;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.8,\"op\":\"stick\",\"stick\":\"right\",\"x\":-1,\"y\":1}") == 0);

    /* Invalid or unrepresentable events fail without claiming success. */
    char tiny[8];
    CHECK(vpad_event_format_json(NULL, buf, sizeof(buf)) == -1);
    CHECK(vpad_event_format_json(&ev, NULL, sizeof(buf)) == -1);
    CHECK(vpad_event_format_json(&ev, buf, 0) == -1);
    CHECK(vpad_event_format_json(&ev, tiny, sizeof(tiny)) == -1 && tiny[0] == '\0');
    ev.time_s = -0.1;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.time_s = NAN;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.time_s = INFINITY;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.time_s = 0.0;
    ev.index = 4;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.index = -1;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.index = 0;
    ev.x = 1.5;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.x = NAN;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.x = 0.0;
    ev.y = -1.5;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.x = 0.0;
    ev.y = 0.0;
    ev.type = VPAD_EVENT_PRESS;
    ev.button = (vpad_button_t)99;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.type = (vpad_event_type_t)99;
    CHECK(vpad_event_format_json(&ev, buf, sizeof(buf)) == -1);

    /* Formatted events round-trip through the scenario loader. */
    vpad_event_t events[10];
    memset(events, 0, sizeof(events));
    events[0].time_s = 0.0;
    events[0].type = VPAD_EVENT_CONNECT;
    events[0].index = 2;
    events[1].time_s = 0.125;
    events[1].type = VPAD_EVENT_NEUTRAL;
    events[2].time_s = 0.25;
    events[2].type = VPAD_EVENT_PRESS;
    events[2].button = VPAD_BUTTON_A;
    events[3].time_s = 0.5;
    events[3].type = VPAD_EVENT_BUTTON;
    events[3].button = VPAD_BUTTON_GUIDE;
    events[3].pressed = false;
    events[4].time_s = 0.75;
    events[4].type = VPAD_EVENT_RELEASE;
    events[4].button = VPAD_BUTTON_DPAD_DOWN;
    events[5].time_s = 1.0;
    events[5].type = VPAD_EVENT_TRIGGER;
    events[5].right = false;
    events[5].trigger = 128;
    events[6].time_s = 1.25;
    events[6].type = VPAD_EVENT_TRIGGER;
    events[6].right = true;
    events[6].trigger = 255;
    events[7].time_s = 1.5;
    events[7].type = VPAD_EVENT_STICK;
    events[7].right = false;
    events[7].x = -1.0;
    events[7].y = 1.0;
    events[8].time_s = 2.0;
    events[8].type = VPAD_EVENT_STICK;
    events[8].right = true;
    events[8].x = 0.5;
    events[8].y = -0.25;
    events[9].time_s = 2.5;
    events[9].type = VPAD_EVENT_DISCONNECT;
    events[9].index = 3;

    char jsonl[4096];
    size_t len = 0;
    jsonl[0] = '\0';
    for (size_t i = 0; i < sizeof(events) / sizeof(events[0]); i++) {
        char line[256];
        int n = vpad_event_format_json(&events[i], line, sizeof(line));
        CHECK(n > 0);
        if (n <= 0) continue;
        CHECK(len + (size_t)n + 2 < sizeof(jsonl));
        if (len + (size_t)n + 2 >= sizeof(jsonl)) break;
        memcpy(jsonl + len, line, (size_t)n);
        len += (size_t)n;
        jsonl[len++] = '\n';
        jsonl[len] = '\0';
    }

    char path[256], err[512];
    CHECK(make_temp_with(jsonl, path, sizeof(path)) == 0);
    vpad_scenario_t sc;
    CHECK(vpad_scenario_load(path, &sc, err, sizeof(err)));
    unlink(path);
    CHECK(sc.count == 10);
    if (sc.count == 10) {
        CHECK(sc.events[0].type == VPAD_EVENT_CONNECT && sc.events[0].index == 2);
        CHECK(sc.events[1].type == VPAD_EVENT_NEUTRAL && fabs(sc.events[1].time_s - 0.125) < 1e-9);
        CHECK(sc.events[2].type == VPAD_EVENT_PRESS && sc.events[2].button == VPAD_BUTTON_A);
        CHECK(sc.events[3].type == VPAD_EVENT_BUTTON && sc.events[3].button == VPAD_BUTTON_GUIDE &&
              !sc.events[3].pressed);
        CHECK(sc.events[4].type == VPAD_EVENT_RELEASE &&
              sc.events[4].button == VPAD_BUTTON_DPAD_DOWN);
        CHECK(sc.events[5].type == VPAD_EVENT_TRIGGER && !sc.events[5].right &&
              sc.events[5].trigger == 128);
        CHECK(sc.events[6].type == VPAD_EVENT_TRIGGER && sc.events[6].right &&
              sc.events[6].trigger == 255);
        CHECK(sc.events[7].type == VPAD_EVENT_STICK && !sc.events[7].right &&
              sc.events[7].x == -1.0 && sc.events[7].y == 1.0);
        CHECK(sc.events[8].type == VPAD_EVENT_STICK && sc.events[8].right &&
              sc.events[8].x == 0.5 && sc.events[8].y == -0.25);
        CHECK(sc.events[9].type == VPAD_EVENT_DISCONNECT && sc.events[9].index == 3);
        CHECK(fabs(sc.events[9].time_s - 2.5) < 1e-9);
    }
    vpad_scenario_free(&sc);
}

static void test_scenario_load_examples(void) {
    vpad_scenario_t sc;
    char err[512];
    CHECK(vpad_scenario_load("examples/press_a.jsonl", &sc, err, sizeof(err)));
    CHECK(sc.count == 8);
    if (sc.count == 8) {
        CHECK(sc.events[0].type == VPAD_EVENT_CONNECT);
        CHECK(sc.events[2].type == VPAD_EVENT_PRESS && sc.events[2].button == VPAD_BUTTON_A);
        CHECK(sc.events[4].type == VPAD_EVENT_TRIGGER && sc.events[4].trigger == 128);
        CHECK(sc.events[5].type == VPAD_EVENT_STICK);
        CHECK(sc.events[7].type == VPAD_EVENT_DISCONNECT);
    }
    vpad_scenario_free(&sc);

    CHECK(vpad_scenario_load("examples/demo.jsonl", &sc, err, sizeof(err)));
    CHECK(sc.count > 8);
    vpad_scenario_free(&sc);

    CHECK(vpad_scenario_load("examples/gate_matrix.jsonl", &sc, err, sizeof(err)));
    CHECK(sc.count >= 20);
    vpad_scenario_free(&sc);
}

static void test_scenario_errors(void) {
    char path[256], err[512];
    vpad_scenario_t sc;
    CHECK(make_temp_with("{\"t\":0.1,\"op\":\"connect\"}\n{\"t\":0.05,\"op\":\"neutral\"}\n",
                         path, sizeof(path)) == 0);
    CHECK(!vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "goes backwards") != NULL && strstr(err, "line 2") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"fly\"}\n", path, sizeof(path)) == 0);
    CHECK(!vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "unknown op") != NULL && strstr(err, "line 1") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"press\",\"button\":\"NOPE\"}\n", path, sizeof(path)) == 0);
    CHECK(!vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "unknown button") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"trigger\",\"axis\":\"LT\",\"value\":300}\n",
                         path, sizeof(path)) == 0);
    CHECK(!vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "trigger") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"stick\",\"stick\":\"left\",\"x\":1.5,\"y\":0}\n",
                         path, sizeof(path)) == 0);
    CHECK(!vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "stick") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"op\":\"neutral\"}\n", path, sizeof(path)) == 0);
    CHECK(!vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "missing numeric") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"connect\",\"index\":9}\n", path, sizeof(path)) == 0);
    CHECK(!vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "index") != NULL);
    unlink(path);

    CHECK(make_temp_with("# comment only\n\n", path, sizeof(path)) == 0);
    CHECK(vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(sc.count == 0);
    vpad_scenario_free(&sc);
    unlink(path);

    CHECK(!vpad_scenario_load("/tmp/vpad_definitely_missing_scenario.jsonl", &sc, err, sizeof(err)));
    CHECK(strstr(err, "cannot open") != NULL);
}

static void test_scenario_apply(void) {
    vpad_device_t dev;
    vpad_device_init(&dev, 0);
    vpad_event_t ev;
    bool emit = false;
    memset(&ev, 0, sizeof(ev));

    ev.type = VPAD_EVENT_CONNECT; ev.index = 3; ev.time_s = 0.0;
    vpad_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.connected && dev.index == 3 && !emit);

    ev.type = VPAD_EVENT_PRESS; ev.button = VPAD_BUTTON_A;
    vpad_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.buttons == 0x1000U && emit);

    ev.type = VPAD_EVENT_RELEASE; ev.button = VPAD_BUTTON_A;
    vpad_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.buttons == 0 && emit);

    ev.type = VPAD_EVENT_BUTTON; ev.button = VPAD_BUTTON_B; ev.pressed = true;
    vpad_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.buttons == 0x2000U && emit);

    ev.type = VPAD_EVENT_TRIGGER; ev.right = true; ev.trigger = 200;
    vpad_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.right_trigger == 200 && emit);

    ev.type = VPAD_EVENT_STICK; ev.right = false; ev.x = -1.0; ev.y = 1.0;
    vpad_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.left_x == -32768 && dev.state.left_y == 32767 && emit);

    ev.type = VPAD_EVENT_NEUTRAL;
    vpad_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.buttons == 0 && dev.state.right_trigger == 0 && dev.state.left_x == 0 && emit);

    ev.type = VPAD_EVENT_PRESS; ev.button = VPAD_BUTTON_X;
    vpad_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.buttons == 0x4000U);
    ev.type = VPAD_EVENT_DISCONNECT;
    vpad_scenario_apply(&ev, &dev, &emit);
    CHECK(!dev.connected && dev.state.buttons == 0);

    ev.type = VPAD_EVENT_PRESS; ev.button = VPAD_BUTTON_A;
    vpad_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.buttons == 0); /* updates after disconnect do not change state */
}

static void test_backends(void) {
    CHECK(vpad_backend_count() >= 7);
    int saw_inject = 0, saw_jsonl = 0, saw_udp = 0, saw_iohid = 0, saw_ojd = 0;
    for (size_t i = 0; i < vpad_backend_count(); i++) {
        const vpad_backend_info_t *info = vpad_backend_info(i);
        CHECK(info && info->name && info->summary && info->spec_example);
        if (!info) continue;
        if (strcmp(info->name, "inject") == 0) saw_inject = 1;
        if (strcmp(info->name, "jsonl") == 0) saw_jsonl = 1;
        if (strcmp(info->name, "udp") == 0) saw_udp = 1;
        if (strcmp(info->name, "iohid") == 0) saw_iohid = 1;
        if (strcmp(info->name, "ojd") == 0) saw_ojd = 1;
    }
    CHECK(saw_inject && saw_jsonl && saw_udp && saw_iohid && saw_ojd);
    CHECK(vpad_backend_info(999) == NULL);

    char err[512];
    vpad_backend_t *b = vpad_backend_open("null", err, sizeof(err));
    CHECK(b != NULL);
    vpad_device_t dev;
    vpad_device_init(&dev, 0);
    CHECK(vpad_backend_connect(b, 0.0, &dev) == 0);
    CHECK(vpad_backend_update(b, 0.1, &dev) == 0);
    CHECK(vpad_backend_disconnect(b, 0.2, &dev) == 0);
    vpad_backend_close(b);

    CHECK(vpad_backend_open("bogus", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "unknown backend") != NULL);
    CHECK(vpad_backend_open("", err, sizeof(err)) == NULL);
    CHECK(vpad_backend_open("udp", err, sizeof(err)) == NULL);
    CHECK(vpad_backend_open("udp:127.0.0.1", err, sizeof(err)) == NULL);
    CHECK(vpad_backend_open("inject", err, sizeof(err)) == NULL);
    CHECK(vpad_backend_open("inject:/tmp/vpad_no_such_socket.sock", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "cannot connect") != NULL);

    /* jsonl backend writes exact wire lines */
    char outpath[] = "/tmp/vpad_jsonl_out_XXXXXX";
    int fd = mkstemp(outpath);
    CHECK(fd >= 0);
    if (fd >= 0) close(fd);
    char spec[256];
    snprintf(spec, sizeof(spec), "jsonl:%s", outpath);
    b = vpad_backend_open(spec, err, sizeof(err));
    CHECK(b != NULL);
    if (b) {
        vpad_device_connect(&dev, true);
        CHECK(vpad_backend_connect(b, 0.0, &dev) == 0);
        vpad_device_set_button(&dev, VPAD_BUTTON_A, true);
        CHECK(vpad_backend_update(b, 0.5, &dev) == 0);
        vpad_device_connect(&dev, false);
        CHECK(vpad_backend_disconnect(b, 1.0, &dev) == 0);
        vpad_backend_close(b);
        FILE *fp = fopen(outpath, "r");
        CHECK(fp != NULL);
        if (fp) {
            char line[512];
            CHECK(fgets(line, sizeof(line), fp) != NULL);
            CHECK(strcmp(line, "{\"action\":\"gpd_connect\",\"index\":0}\n") == 0);
            CHECK(fgets(line, sizeof(line), fp) != NULL);
            {
                const char *prefix = "{\"action\":\"gpd_update\",\"index\":0,\"buttons\":4096,";
                CHECK(strncmp(line, prefix, strlen(prefix)) == 0);
            }
            CHECK(fgets(line, sizeof(line), fp) != NULL);
            CHECK(strcmp(line, "{\"action\":\"gpd_disconnect\",\"index\":0}\n") == 0);
            CHECK(fgets(line, sizeof(line), fp) == NULL);
            fclose(fp);
        }
        unlink(outpath);
    }

    /* dump backend trace */
    char dumppath[] = "/tmp/vpad_dump_out_XXXXXX";
    fd = mkstemp(dumppath);
    CHECK(fd >= 0);
    if (fd >= 0) close(fd);
    snprintf(spec, sizeof(spec), "dump:%s", dumppath);
    b = vpad_backend_open(spec, err, sizeof(err));
    CHECK(b != NULL);
    if (b) {
        vpad_device_init(&dev, 0);
        vpad_device_connect(&dev, true);
        CHECK(vpad_backend_connect(b, 0.0, &dev) == 0);
        vpad_device_set_button(&dev, VPAD_BUTTON_A, true);
        CHECK(vpad_backend_update(b, 0.1, &dev) == 0);
        vpad_device_set_button(&dev, VPAD_BUTTON_A, false);
        CHECK(vpad_backend_update(b, 0.2, &dev) == 0);
        vpad_device_connect(&dev, false);
        CHECK(vpad_backend_disconnect(b, 0.3, &dev) == 0);
        vpad_backend_close(b);
        FILE *fp = fopen(dumppath, "r");
        CHECK(fp != NULL);
        if (fp) {
            char content[1024];
            size_t n = fread(content, 1, sizeof(content) - 1, fp);
            content[n] = '\0';
            fclose(fp);
            CHECK(strstr(content, "connect index=0") != NULL);
            CHECK(strstr(content, "buttons=0x1000") != NULL);
            CHECK(strstr(content, "disconnect index=0 (2 updates, 2 button edges)") != NULL);
        }
        unlink(dumppath);
    }
}

static void bytes_to_hex(const uint8_t *bytes, size_t len, char *out) {
    static const char kHex[] = "0123456789abcdef";
    for (size_t i = 0; i < len; ++i) {
        out[i * 2] = kHex[bytes[i] >> 4];
        out[i * 2 + 1] = kHex[bytes[i] & 0x0fU];
    }
    out[len * 2] = '\0';
}

static void test_ojd_crypto_and_frame(void) {
    uint8_t digest[32];
    char hex[65];
    char out_hex[65];

    vpad_ojd_sha256((const uint8_t *)"abc", 3, digest);
    bytes_to_hex(digest, sizeof(digest), hex);
    CHECK(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);

    vpad_ojd_sha256((const uint8_t *)"", 0, digest);
    bytes_to_hex(digest, sizeof(digest), hex);
    CHECK(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);

    /* Two-block message crossing the 56-byte padding boundary. */
    const char *sha_vec = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    vpad_ojd_sha256((const uint8_t *)sha_vec, strlen(sha_vec), digest);
    bytes_to_hex(digest, sizeof(digest), hex);
    CHECK(strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0);

    /* RFC 4231 test case 1. */
    uint8_t key20[20];
    memset(key20, 0x0b, sizeof(key20));
    vpad_ojd_hmac_sha256_hex(key20, sizeof(key20), (const uint8_t *)"Hi There", 8, out_hex);
    CHECK(strcmp(out_hex, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7") == 0);

    /* OJD token proof vector: key = SHA256(token), message uses empty origin/port lines. */
    vpad_ojd_sha256((const uint8_t *)"ojd_test_token", 14, digest);
    vpad_ojd_hmac_sha256_hex(digest, sizeof(digest),
                             (const uint8_t *)"OpenJoystickDriver endpoint hello 1\n"
                                               "dGVzdC1ub25jZQ\n\n\n",
                             53, out_hex);
    CHECK(strcmp(out_hex, "0f5e438473634c066b8d4e58b04b2c6c9b4e1092a85b8f115ab268c67249abe6") == 0);

    /* Frame serialization: button names, axis signs (vpad Y up, OJD Y down) and trigger scale. */
    vpad_device_t dev;
    vpad_device_init(&dev, 0);
    vpad_device_connect(&dev, true);
    CHECK(vpad_device_set_button(&dev, VPAD_BUTTON_DPAD_UP, true));
    CHECK(vpad_device_set_button(&dev, VPAD_BUTTON_L3, true));
    CHECK(vpad_device_set_button(&dev, VPAD_BUTTON_LB, true));
    CHECK(vpad_device_set_button(&dev, VPAD_BUTTON_GUIDE, true));
    CHECK(vpad_device_set_button(&dev, VPAD_BUTTON_A, true));
    CHECK(vpad_device_set_button(&dev, VPAD_BUTTON_B, true));
    vpad_device_set_trigger(&dev, false, 128);
    vpad_device_set_trigger(&dev, true, 255);
    vpad_device_set_stick(&dev, false, 0.5, 0.5);
    vpad_device_set_stick(&dev, true, -0.25, -0.5);
    char frame[768];
    int n = vpad_ojd_format_frame(&dev, frame, sizeof(frame));
    CHECK(n > 0);
    CHECK(strcmp(frame,
                 "{\"apiVersion\":\"openjoystickdriver/v1alpha6\",\"kind\":\"Frame\","
                 "\"buttons\":[\"DpadUp\",\"LeftStickClick\",\"LeftShoulder\",\"Guide\","
                 "\"South\",\"East\"],\"axes\":{\"LeftStickX\":0.5000,\"LeftStickY\":-0.5000,"
                 "\"RightStickX\":-0.2500,\"RightStickY\":0.5000,\"LeftTrigger\":0.5020,"
                 "\"RightTrigger\":1.0000}}") == 0);
    CHECK(n == (int)strlen(frame));
    CHECK(vpad_ojd_format_frame(&dev, frame, 16) == -1);

    vpad_device_neutral(&dev);
    n = vpad_ojd_format_frame(&dev, frame, sizeof(frame));
    CHECK(n > 0);
    CHECK(strstr(frame, "\"buttons\":[]") != NULL);
    CHECK(strstr(frame, "\"LeftStickX\":0.0000") != NULL);
    CHECK(strstr(frame, "\"LeftStickY\":0.0000") != NULL);
    CHECK(strstr(frame, "\"RightTrigger\":0.0000") != NULL);
    CHECK(strstr(frame, "-0.0000") == NULL);
}

static void test_ojd_config_errors(void) {
    char err[512];
    char saved_token[256];
    char saved_name[256];
    char saved_socket[256];
    const char *old_token = getenv("VPAD_OJD_TOKEN");
    const char *old_name = getenv("VPAD_OJD_TOKEN_NAME");
    const char *old_socket = getenv("VPAD_OJD_SOCKET");
    int had_token = old_token && strlen(old_token) < sizeof(saved_token);
    int had_name = old_name && strlen(old_name) < sizeof(saved_name);
    int had_socket = old_socket && strlen(old_socket) < sizeof(saved_socket);
    if (had_token) snprintf(saved_token, sizeof(saved_token), "%s", old_token);
    if (had_name) snprintf(saved_name, sizeof(saved_name), "%s", old_name);
    if (had_socket) snprintf(saved_socket, sizeof(saved_socket), "%s", old_socket);

    unsetenv("VPAD_OJD_TOKEN");
    unsetenv("VPAD_OJD_TOKEN_NAME");
    unsetenv("VPAD_OJD_SOCKET");
    CHECK(vpad_backend_open("ojd", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "VPAD_OJD_TOKEN") != NULL);

    setenv("VPAD_OJD_TOKEN", "ojd_test_token", 1);
    CHECK(vpad_backend_open("ojd:bogus", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "unknown profile") != NULL);
    CHECK(vpad_backend_open("ojd:", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "empty") != NULL);

    setenv("VPAD_OJD_TOKEN_NAME", "bad name", 1);
    CHECK(vpad_backend_open("ojd", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "VPAD_OJD_TOKEN_NAME") != NULL);
    unsetenv("VPAD_OJD_TOKEN_NAME");

    /* A valid configuration opens without touching the socket; playback connects later. */
    setenv("VPAD_OJD_SOCKET", "/tmp/vpad_no_such_ojd_endpoint.sock", 1);
    vpad_backend_t *b = vpad_backend_open("ojd:generic", err, sizeof(err));
    CHECK(b != NULL);
    if (b) vpad_backend_close(b);
    b = vpad_backend_open("ojd:GameControllerCompatible", err, sizeof(err));
    CHECK(b != NULL);
    if (b) vpad_backend_close(b);

    if (had_token) setenv("VPAD_OJD_TOKEN", saved_token, 1); else unsetenv("VPAD_OJD_TOKEN");
    if (had_name) setenv("VPAD_OJD_TOKEN_NAME", saved_name, 1); else unsetenv("VPAD_OJD_TOKEN_NAME");
    if (had_socket) setenv("VPAD_OJD_SOCKET", saved_socket, 1); else unsetenv("VPAD_OJD_SOCKET");
}

int main(void) {
    test_buttons();
    test_remap();
    test_device_state();
    test_axis_conversion();
    test_json();
    test_event_format_json();
    test_scenario_load_examples();
    test_scenario_errors();
    test_scenario_apply();
    test_backends();
    test_ojd_crypto_and_frame();
    test_ojd_config_errors();
    if (g_failures == 0) {
        printf("test_vpad: all %d checks passed\n", g_checks);
        return 0;
    }
    fprintf(stderr, "test_vpad: %d of %d checks FAILED\n", g_failures, g_checks);
    return 1;
}
