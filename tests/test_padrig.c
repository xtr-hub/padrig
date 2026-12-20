/* test_padrig.c: dependency-free unit tests for padrig core, scenario parser and backends. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "padrig/backend.h"
#include "padrig/gamepad.h"
#include "padrig/remap.h"
#include "padrig/scenario.h"
#include "../src/backends/backend_ojd.h"
#include "../src/backends/backend_socket.h"

#include <math.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <afunix.h>
#include <io.h>
#define unlink _unlink
#define close _close
/* No /tmp on Windows; keep temp files in build/ (gitignored, always present). */
#define PADRIG_TEST_TMP "build/"
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#define PADRIG_TEST_TMP "/tmp/"
#endif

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
#ifdef _WIN32
        int w = _write(fd, s + off, (unsigned int)(n - off));
#else
        ssize_t w = write(fd, s + off, n - off);
#endif
        if (w <= 0) break;
        off += (size_t)w;
    }
}

static int make_temp_with(const char *content, char *path, size_t cap) {
    char tmpl[] = PADRIG_TEST_TMP "padrig_test_XXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) return -1;
    write_all_fd(fd, content);
    close(fd);
    if (strlen(tmpl) + 1 > cap) return -1;
    memcpy(path, tmpl, strlen(tmpl) + 1);
    return 0;
}

/* Like make_temp_with but writes an explicit byte count, so embedded NULs survive. */
static int make_temp_bytes(const char *data, size_t len, char *path, size_t cap) {
    char tmpl[] = PADRIG_TEST_TMP "padrig_test_XXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) return -1;
    size_t off = 0;
    while (off < len) {
#ifdef _WIN32
        int w = _write(fd, data + off, (unsigned int)(len - off));
#else
        ssize_t w = write(fd, data + off, len - off);
#endif
        if (w <= 0) break;
        off += (size_t)w;
    }
    close(fd);
    if (strlen(tmpl) + 1 > cap) return -1;
    memcpy(path, tmpl, strlen(tmpl) + 1);
    return 0;
}

static void test_buttons(void) {
    uint16_t seen = 0;
    for (int i = 0; i < (int)PADRIG_BUTTON_COUNT; i++) {
        padrig_button_t b = (padrig_button_t)i;
        uint16_t bit = padrig_button_bit(b);
        CHECK(bit != 0);
        CHECK((seen & bit) == 0);
        seen = (uint16_t)(seen | bit);
        const char *name = padrig_button_name(b);
        CHECK(name && name[0]);
        padrig_button_t out = PADRIG_BUTTON_A;
        CHECK(padrig_button_from_name(name, &out));
        CHECK(out == b);
    }
    CHECK(seen == 0xf7ffU); /* 0x0800 is intentionally unassigned; GUIDE=0x0400 */
    padrig_button_t out;
    CHECK(padrig_button_from_name("a", &out) && out == PADRIG_BUTTON_A);
    CHECK(padrig_button_from_name("L1", &out) && out == PADRIG_BUTTON_LB);
    CHECK(padrig_button_from_name("right_stick", &out) && out == PADRIG_BUTTON_R3);
    CHECK(padrig_button_from_name("home", &out) && out == PADRIG_BUTTON_GUIDE);
    CHECK(padrig_button_from_name("dpad_up", &out) && out == PADRIG_BUTTON_DPAD_UP);
    CHECK(padrig_button_from_name("select", &out) && out == PADRIG_BUTTON_BACK);
    CHECK(!padrig_button_from_name("nope", &out));
    CHECK(!padrig_button_from_name(NULL, &out));
    CHECK(padrig_button_bit((padrig_button_t)99) == 0);
    CHECK(strcmp(padrig_button_name((padrig_button_t)99), "UNKNOWN") == 0);
}

static void test_remap(void) {
    padrig_remap_t r;
    char err[256];
    padrig_remap_init(&r);
    for (int i = 0; i < (int)PADRIG_BUTTON_COUNT; i++) CHECK(r.buttons[i] == (padrig_button_t)i);
    CHECK(!r.trigger_right[0] && r.trigger_right[1]);

    CHECK(padrig_remap_parse(&r, "A=B,B=A,X=Y,Y=X,LT=RT,RT=LT", err, sizeof(err)));
    CHECK(r.buttons[PADRIG_BUTTON_A] == PADRIG_BUTTON_B);
    CHECK(r.buttons[PADRIG_BUTTON_B] == PADRIG_BUTTON_A);
    CHECK(r.buttons[PADRIG_BUTTON_X] == PADRIG_BUTTON_Y);
    CHECK(r.buttons[PADRIG_BUTTON_Y] == PADRIG_BUTTON_X);
    CHECK(r.trigger_right[0] && !r.trigger_right[1]);

    padrig_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = PADRIG_EVENT_PRESS;
    ev.button = PADRIG_BUTTON_A;
    CHECK(padrig_remap_apply_event(&r, &ev) && ev.button == PADRIG_BUTTON_B);
    ev.type = PADRIG_EVENT_RELEASE;
    ev.button = PADRIG_BUTTON_B;
    CHECK(padrig_remap_apply_event(&r, &ev) && ev.button == PADRIG_BUTTON_A);
    ev.type = PADRIG_EVENT_BUTTON;
    ev.button = PADRIG_BUTTON_X;
    ev.pressed = true;
    CHECK(padrig_remap_apply_event(&r, &ev) && ev.button == PADRIG_BUTTON_Y && ev.pressed);
    ev.type = PADRIG_EVENT_TRIGGER;
    ev.right = false;
    ev.trigger = 128;
    CHECK(padrig_remap_apply_event(&r, &ev) && ev.right && ev.trigger == 128);
    ev.type = PADRIG_EVENT_TRIGGER;
    ev.right = true;
    CHECK(padrig_remap_apply_event(&r, &ev) && !ev.right);
    ev.type = PADRIG_EVENT_STICK;
    ev.right = false;
    CHECK(padrig_remap_apply_event(&r, &ev) && !ev.right);
    ev.type = PADRIG_EVENT_NEUTRAL;
    CHECK(padrig_remap_apply_event(&r, &ev));
    CHECK(padrig_remap_apply_event(NULL, &ev)); /* NULL remap is identity */
    CHECK(!padrig_remap_apply_event(&r, NULL));

    /* Aliases, whitespace, mixed case, and a three-cycle. */
    CHECK(padrig_remap_parse(&r, " l1 = RB , RB = START , START = LB ", err, sizeof(err)));
    CHECK(r.buttons[PADRIG_BUTTON_LB] == PADRIG_BUTTON_RB);
    CHECK(r.buttons[PADRIG_BUTTON_RB] == PADRIG_BUTTON_START);
    CHECK(r.buttons[PADRIG_BUTTON_START] == PADRIG_BUTTON_LB);
    CHECK(padrig_remap_parse(&r, "lt=rt,rt=lt", err, sizeof(err)));
    CHECK(r.trigger_right[0] && !r.trigger_right[1]);
    CHECK(padrig_remap_parse(&r, "A=A,LT=LT", err, sizeof(err))); /* identity is valid */

    CHECK(!padrig_remap_parse(&r, "", err, sizeof(err)));
    CHECK(strstr(err, "empty") != NULL);
    CHECK(!padrig_remap_parse(&r, "A=B", err, sizeof(err)));
    CHECK(strstr(err, "not one-to-one") != NULL);
    CHECK(!padrig_remap_parse(&r, "LT=RT", err, sizeof(err)));
    CHECK(strstr(err, "not one-to-one") != NULL);
    CHECK(!padrig_remap_parse(&r, "A=B,B=X", err, sizeof(err)));
    CHECK(strstr(err, "not one-to-one") != NULL);
    CHECK(!padrig_remap_parse(&r, "A=Z", err, sizeof(err)));
    CHECK(strstr(err, "unknown destination") != NULL);
    CHECK(!padrig_remap_parse(&r, "Q=A", err, sizeof(err)));
    CHECK(strstr(err, "unknown source") != NULL);
    CHECK(!padrig_remap_parse(&r, "A=RT", err, sizeof(err)));
    CHECK(strstr(err, "mapped separately") != NULL);
    CHECK(!padrig_remap_parse(&r, "A=B,A=X", err, sizeof(err)));
    CHECK(strstr(err, "more than once") != NULL);
    CHECK(!padrig_remap_parse(&r, "A=B,B=A,", err, sizeof(err)));
    CHECK(!padrig_remap_parse(&r, "A", err, sizeof(err)));
    CHECK(!padrig_remap_parse(&r, "A==B", err, sizeof(err)));
    /* Untrusted control names are escaped, not echoed raw into the terminal. */
    CHECK(!padrig_remap_parse(&r, "A\x1b[31mX=B", err, sizeof(err)));
    CHECK(strstr(err, "unknown source") != NULL);
    CHECK(strstr(err, "\\x1b") != NULL);
    CHECK(strchr(err, '\x1b') == NULL);
    CHECK(!padrig_remap_parse(&r, "A=B\x1b[31mX", err, sizeof(err)));
    CHECK(strstr(err, "unknown destination") != NULL);
    CHECK(strstr(err, "\\x1b") != NULL);
    CHECK(strchr(err, '\x1b') == NULL);
    /* A failed parse resets to identity. */
    CHECK(r.buttons[PADRIG_BUTTON_A] == PADRIG_BUTTON_A);
    CHECK(r.buttons[PADRIG_BUTTON_B] == PADRIG_BUTTON_B);
    CHECK(!r.trigger_right[0] && r.trigger_right[1]);
}

static void test_device_state(void) {
    padrig_device_t dev;
    padrig_device_init(&dev, 7);
    CHECK(dev.index == 0); /* out-of-range clamps to 0 */
    CHECK(!dev.connected);
    padrig_device_init(&dev, 2);
    CHECK(dev.index == 2);
    padrig_device_connect(&dev, true);
    CHECK(dev.connected);
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_A, true));
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_Y, true));
    CHECK(dev.state.buttons == (0x1000U | 0x8000U));
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_A, false));
    CHECK(dev.state.buttons == 0x8000U);
    CHECK(!padrig_device_set_button(&dev, (padrig_button_t)99, true));
    padrig_device_set_trigger(&dev, false, 200);
    padrig_device_set_trigger(&dev, true, 55);
    CHECK(dev.state.left_trigger == 200 && dev.state.right_trigger == 55);
    padrig_device_set_stick(&dev, false, 1.0, -1.0);
    CHECK(dev.state.left_x == 32767 && dev.state.left_y == -32768);
    padrig_device_set_stick(&dev, true, 2.0, -2.0); /* clamped */
    CHECK(dev.state.right_x == 32767 && dev.state.right_y == -32768);
    padrig_device_set_stick(&dev, true, 0.5, -0.5);
    CHECK(dev.state.right_x == 16384 && dev.state.right_y == -16384);
    padrig_device_connect(&dev, false);
    CHECK(!dev.connected);
    CHECK(dev.state.buttons == 0 && dev.state.left_trigger == 0 && dev.state.left_x == 0);
    padrig_device_connect(&dev, true);
    padrig_device_set_button(&dev, PADRIG_BUTTON_B, true);
    CHECK(dev.state.buttons == 0x2000U);
    padrig_device_neutral(&dev);
    CHECK(dev.state.buttons == 0);
}

static void test_axis_conversion(void) {
    CHECK(padrig_axis_from_unit(0.0) == 0);
    CHECK(padrig_axis_from_unit(1.0) == 32767);
    CHECK(padrig_axis_from_unit(-1.0) == -32768);
    CHECK(padrig_axis_from_unit(5.0) == 32767);
    CHECK(padrig_axis_from_unit(-5.0) == -32768);
    CHECK(padrig_axis_from_unit(0.5) == 16384);
    CHECK(padrig_axis_from_unit(-0.5) == -16384);
    CHECK(fabs(padrig_axis_to_unit(-32768) + 1.0) < 1e-9);
    CHECK(fabs(padrig_axis_to_unit(32767) - 1.0) < 1e-9);
    /* The largest double below 0.5 must round to 0; add-then-truncate slipped it
     * to -1 because scaled - 0.5 rounds up to -1.0. The hex float pins the exact
     * boundary (times 32768 is an exact power-of-two scale) so the test never
     * depends on how a decimal literal parses at the rounding boundary. */
    CHECK(padrig_axis_from_unit(-0x1.fffffffffffffp-17) == 0);
}

static void test_json(void) {
    padrig_device_t dev;
    padrig_device_init(&dev, 2);
    char buf[256];
    CHECK(padrig_device_format_gpd_connect(&dev, buf, sizeof(buf)) == (int)strlen(buf));
    CHECK(strcmp(buf, "{\"action\":\"gpd_connect\",\"index\":2}") == 0);
    CHECK(padrig_device_format_gpd_disconnect(&dev, buf, sizeof(buf)) == (int)strlen(buf));
    CHECK(strcmp(buf, "{\"action\":\"gpd_disconnect\",\"index\":2}") == 0);
    dev.state.buttons = 0x1000U;
    dev.state.left_trigger = 128;
    dev.state.right_trigger = 255;
    dev.state.left_x = -32768;
    dev.state.left_y = 32767;
    dev.state.right_x = 16384;
    dev.state.right_y = -16384;
    CHECK(padrig_device_format_gpd_update(&dev, buf, sizeof(buf)) == (int)strlen(buf));
    CHECK(strcmp(buf,
                 "{\"action\":\"gpd_update\",\"index\":2,\"buttons\":4096,"
                 "\"left_trigger\":128,\"right_trigger\":255,\"left_thumb_x\":-32768,"
                 "\"left_thumb_y\":32767,\"right_thumb_x\":16384,\"right_thumb_y\":-16384}") == 0);
    char tiny[8];
    CHECK(padrig_device_format_gpd_update(&dev, tiny, sizeof(tiny)) == -1);
    CHECK(padrig_device_format_gpd_connect(NULL, buf, sizeof(buf)) == -1);
    padrig_device_t other = dev;
    CHECK(padrig_state_equal(&dev.state, &other.state));
    other.state.buttons ^= 1U;
    CHECK(!padrig_state_equal(&dev.state, &other.state));
}

static void test_event_format_json(void) {
    char buf[512];
    padrig_event_t ev;
    memset(&ev, 0, sizeof(ev));

    ev.time_s = 0.100;
    ev.type = PADRIG_EVENT_CONNECT;
    ev.index = 3;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == (int)strlen(buf));
    CHECK(strcmp(buf, "{\"t\":0.1,\"op\":\"connect\",\"index\":3}") == 0);

    ev.time_s = 0.200;
    ev.type = PADRIG_EVENT_DISCONNECT;
    ev.index = 2;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.2,\"op\":\"disconnect\",\"index\":2}") == 0);

    ev.time_s = 0.300;
    ev.type = PADRIG_EVENT_NEUTRAL;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.3,\"op\":\"neutral\"}") == 0);

    ev.time_s = 0.400;
    ev.type = PADRIG_EVENT_PRESS;
    ev.button = PADRIG_BUTTON_A;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.4,\"op\":\"press\",\"button\":\"A\"}") == 0);

    ev.time_s = 0.500;
    ev.type = PADRIG_EVENT_RELEASE;
    ev.button = PADRIG_BUTTON_B;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.5,\"op\":\"release\",\"button\":\"B\"}") == 0);

    ev.time_s = 0.600;
    ev.type = PADRIG_EVENT_BUTTON;
    ev.button = PADRIG_BUTTON_X;
    ev.pressed = false;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.6,\"op\":\"button\",\"button\":\"X\",\"pressed\":false}") == 0);
    ev.pressed = true;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strstr(buf, "\"pressed\":true") != NULL);

    ev.time_s = 0.700;
    ev.type = PADRIG_EVENT_TRIGGER;
    ev.right = false;
    ev.trigger = 128;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.7,\"op\":\"trigger\",\"axis\":\"LT\",\"value\":128}") == 0);
    ev.right = true;
    ev.trigger = 255;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.7,\"op\":\"trigger\",\"axis\":\"RT\",\"value\":255}") == 0);

    ev.time_s = 0.800;
    ev.type = PADRIG_EVENT_STICK;
    ev.right = false;
    ev.x = 0.75;
    ev.y = -0.25;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.8,\"op\":\"stick\",\"stick\":\"left\",\"x\":0.75,\"y\":-0.25}") == 0);
    ev.right = true;
    ev.x = -1.0;
    ev.y = 1.0;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"t\":0.8,\"op\":\"stick\",\"stick\":\"right\",\"x\":-1,\"y\":1}") == 0);

    /* Invalid or unrepresentable events are rejected. */
    char tiny[8];
    CHECK(padrig_event_format_json(NULL, buf, sizeof(buf)) == -1);
    CHECK(padrig_event_format_json(&ev, NULL, sizeof(buf)) == -1);
    CHECK(padrig_event_format_json(&ev, buf, 0) == -1);
    CHECK(padrig_event_format_json(&ev, tiny, sizeof(tiny)) == -1 && tiny[0] == '\0');
    ev.time_s = -0.1;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.time_s = NAN;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.time_s = INFINITY;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.time_s = 0.0;
    ev.index = 4;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.index = -1;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.index = 0;
    ev.x = 1.5;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.x = NAN;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.x = 0.0;
    ev.y = -1.5;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.x = 0.0;
    ev.y = 0.0;
    /* Subnormals are rejected by the parser, so format must refuse them too or
     * its own output would not re-load (5e-324 is the smallest subnormal). */
    ev.x = 5e-324;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.x = 0.0;
    ev.time_s = 5e-324;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.time_s = 0.0;
    ev.type = PADRIG_EVENT_PRESS;
    ev.button = (padrig_button_t)99;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == -1);
    ev.type = (padrig_event_type_t)99;
    CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) == -1);

    /* Formatted events round-trip through the scenario loader. */
    padrig_event_t events[10];
    memset(events, 0, sizeof(events));
    events[0].time_s = 0.0;
    events[0].type = PADRIG_EVENT_CONNECT;
    events[0].index = 2;
    events[1].time_s = 0.125;
    events[1].type = PADRIG_EVENT_NEUTRAL;
    events[2].time_s = 0.25;
    events[2].type = PADRIG_EVENT_PRESS;
    events[2].button = PADRIG_BUTTON_A;
    events[3].time_s = 0.5;
    events[3].type = PADRIG_EVENT_BUTTON;
    events[3].button = PADRIG_BUTTON_GUIDE;
    events[3].pressed = false;
    events[4].time_s = 0.75;
    events[4].type = PADRIG_EVENT_RELEASE;
    events[4].button = PADRIG_BUTTON_DPAD_DOWN;
    events[5].time_s = 1.0;
    events[5].type = PADRIG_EVENT_TRIGGER;
    events[5].right = false;
    events[5].trigger = 128;
    events[6].time_s = 1.25;
    events[6].type = PADRIG_EVENT_TRIGGER;
    events[6].right = true;
    events[6].trigger = 255;
    events[7].time_s = 1.5;
    events[7].type = PADRIG_EVENT_STICK;
    events[7].right = false;
    events[7].x = -1.0;
    events[7].y = 1.0;
    events[8].time_s = 2.0;
    events[8].type = PADRIG_EVENT_STICK;
    events[8].right = true;
    events[8].x = 0.5;
    events[8].y = -0.25;
    events[9].time_s = 2.5;
    events[9].type = PADRIG_EVENT_DISCONNECT;
    events[9].index = 3;

    char jsonl[4096];
    size_t len = 0;
    jsonl[0] = '\0';
    for (size_t i = 0; i < sizeof(events) / sizeof(events[0]); i++) {
        char line[256];
        int n = padrig_event_format_json(&events[i], line, sizeof(line));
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
    padrig_scenario_t sc;
    CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
    unlink(path);
    CHECK(sc.count == 10);
    if (sc.count == 10) {
        CHECK(sc.events[0].type == PADRIG_EVENT_CONNECT && sc.events[0].index == 2);
        CHECK(sc.events[1].type == PADRIG_EVENT_NEUTRAL && fabs(sc.events[1].time_s - 0.125) < 1e-9);
        CHECK(sc.events[2].type == PADRIG_EVENT_PRESS && sc.events[2].button == PADRIG_BUTTON_A);
        CHECK(sc.events[3].type == PADRIG_EVENT_BUTTON && sc.events[3].button == PADRIG_BUTTON_GUIDE &&
              !sc.events[3].pressed);
        CHECK(sc.events[4].type == PADRIG_EVENT_RELEASE &&
              sc.events[4].button == PADRIG_BUTTON_DPAD_DOWN);
        CHECK(sc.events[5].type == PADRIG_EVENT_TRIGGER && !sc.events[5].right &&
              sc.events[5].trigger == 128);
        CHECK(sc.events[6].type == PADRIG_EVENT_TRIGGER && sc.events[6].right &&
              sc.events[6].trigger == 255);
        CHECK(sc.events[7].type == PADRIG_EVENT_STICK && !sc.events[7].right &&
              sc.events[7].x == -1.0 && sc.events[7].y == 1.0);
        CHECK(sc.events[8].type == PADRIG_EVENT_STICK && sc.events[8].right &&
              sc.events[8].x == 0.5 && sc.events[8].y == -0.25);
        CHECK(sc.events[9].type == PADRIG_EVENT_DISCONNECT && sc.events[9].index == 3);
        CHECK(fabs(sc.events[9].time_s - 2.5) < 1e-9);
    }
    padrig_scenario_free(&sc);

    /* High-precision values must survive format->parse exactly: a fixed %.9g
     * dropped digits past 9 significant and flipped the int16 an axis maps to. */
    {
        padrig_event_t hi;
        memset(&hi, 0, sizeof(hi));
        hi.type = PADRIG_EVENT_STICK;
        hi.time_s = 0.12345678901234567;
        hi.x = -2.5 / 32768.0;
        hi.y = 1.5 / 32767.0;
        char line[256], hi_jsonl[300], p[256], e[512];
        CHECK(padrig_event_format_json(&hi, line, sizeof(line)) > 0);
        snprintf(hi_jsonl, sizeof(hi_jsonl), "%s\n", line);
        CHECK(make_temp_with(hi_jsonl, p, sizeof(p)) == 0);
        padrig_scenario_t s2;
        CHECK(padrig_scenario_load(p, &s2, e, sizeof(e)));
        unlink(p);
        CHECK(s2.count == 1);
        if (s2.count == 1) {
            CHECK(s2.events[0].x == hi.x && s2.events[0].y == hi.y);
            CHECK(s2.events[0].time_s == hi.time_s);
            CHECK(padrig_axis_from_unit(s2.events[0].x) == padrig_axis_from_unit(hi.x));
            CHECK(padrig_axis_from_unit(s2.events[0].y) == padrig_axis_from_unit(hi.y));
        }
        padrig_scenario_free(&s2);
    }
}

static void test_locale_independence(void) {
    /* An embedder may call setlocale(LC_ALL, ""); the wire must still use '.'
     * decimals and the loader must still parse them. Skip if no comma locale. */
    char saved[64];
    const char *cur = setlocale(LC_NUMERIC, NULL);
    snprintf(saved, sizeof(saved), "%s", cur ? cur : "C");
    const char *tries[] = {"de_DE.UTF-8", "de_DE", "German", "fr_FR.UTF-8", "fr_FR"};
    int comma = 0;
    for (size_t i = 0; i < sizeof(tries) / sizeof(tries[0]); ++i) {
        if (setlocale(LC_NUMERIC, tries[i])) {
            char probe[16];
            snprintf(probe, sizeof(probe), "%.1f", 0.5);
            if (strchr(probe, ',')) { comma = 1; break; }
        }
    }
    if (comma) {
        padrig_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.time_s = 0.125;
        ev.type = PADRIG_EVENT_STICK;
        ev.x = 0.5;
        ev.y = -0.25;
        char buf[256];
        CHECK(padrig_event_format_json(&ev, buf, sizeof(buf)) > 0);
        CHECK(strstr(buf, "\"x\":0.5") != NULL);
        CHECK(strstr(buf, "\"y\":-0.25") != NULL);
        CHECK(strstr(buf, "0,5") == NULL && strstr(buf, "0,125") == NULL);
        char path[256], err[512];
        CHECK(make_temp_with(
            "{\"t\":0.125,\"op\":\"stick\",\"stick\":\"left\",\"x\":0.5,\"y\":-0.25}\n",
            path, sizeof(path)) == 0);
        padrig_scenario_t sc;
        CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(sc.count == 1);
        if (sc.count == 1) CHECK(sc.events[0].x == 0.5 && sc.events[0].y == -0.25);
        padrig_scenario_free(&sc);
        unlink(path);
    }
    setlocale(LC_NUMERIC, saved);
}

static void test_scenario_load_examples(void) {
    padrig_scenario_t sc;
    char err[512];
    CHECK(padrig_scenario_load("examples/press_a.jsonl", &sc, err, sizeof(err)));
    CHECK(sc.count == 8);
    if (sc.count == 8) {
        CHECK(sc.events[0].type == PADRIG_EVENT_CONNECT);
        CHECK(sc.events[2].type == PADRIG_EVENT_PRESS && sc.events[2].button == PADRIG_BUTTON_A);
        CHECK(sc.events[4].type == PADRIG_EVENT_TRIGGER && sc.events[4].trigger == 128);
        CHECK(sc.events[5].type == PADRIG_EVENT_STICK);
        CHECK(sc.events[7].type == PADRIG_EVENT_DISCONNECT);
    }
    padrig_scenario_free(&sc);

    CHECK(padrig_scenario_load("examples/demo.jsonl", &sc, err, sizeof(err)));
    CHECK(sc.count > 8);
    padrig_scenario_free(&sc);

    CHECK(padrig_scenario_load("examples/gate_matrix.jsonl", &sc, err, sizeof(err)));
    CHECK(sc.count >= 20);
    padrig_scenario_free(&sc);
}

static void test_scenario_errors(void) {
    char path[256], err[512];
    padrig_scenario_t sc;
    CHECK(make_temp_with("{\"t\":0.1,\"op\":\"connect\"}\n{\"t\":0.05,\"op\":\"neutral\"}\n",
                         path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "goes backwards") != NULL && strstr(err, "line 2") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"fly\"}\n", path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "unknown op") != NULL && strstr(err, "line 1") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"press\",\"button\":\"NOPE\"}\n", path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "unknown button") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"trigger\",\"axis\":\"LT\",\"value\":300}\n",
                         path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "trigger") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"stick\",\"stick\":\"left\",\"x\":1.5,\"y\":0}\n",
                         path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "stick") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"op\":\"neutral\"}\n", path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "missing numeric") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"connect\",\"index\":9}\n", path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "index") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"connect\",\"index\":1.5}\n", path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "integer") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"connect\",\"index\":NaN}\n", path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "finite") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":NaN,\"op\":\"connect\"}\n", path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "finite") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":Infinity,\"op\":\"connect\"}\n", path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "finite") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"trigger\",\"axis\":\"LT\",\"value\":NaN}\n",
                         path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "finite") != NULL);
    unlink(path);

    /* The format is JSON: strtod-lax tokens (hex, leading +, bare .5, trailing 5.,
     * leading zeros) must be rejected even though strtod would accept them. */
    const char *lax_numbers[] = { "0x10", "+1", ".5", "5.", "01", "0x1p2", "1e", "--1" };
    for (size_t i = 0; i < sizeof(lax_numbers) / sizeof(lax_numbers[0]); ++i) {
        char line[128];
        snprintf(line, sizeof(line), "{\"t\":%s,\"op\":\"neutral\"}\n", lax_numbers[i]);
        CHECK(make_temp_with(line, path, sizeof(path)) == 0);
        CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
        unlink(path);
    }
    /* Scientific notation and a plain fraction are valid JSON and still load. */
    CHECK(make_temp_with("{\"t\":1e-3,\"op\":\"neutral\"}\n", path, sizeof(path)) == 0);
    CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(sc.count == 1);
    padrig_scenario_free(&sc);
    unlink(path);

    /* Trigger values round half away from zero (exact decimal midpoints). */
    CHECK(make_temp_with("{\"t\":0,\"op\":\"trigger\",\"axis\":\"LT\",\"value\":0.5}\n",
                         path, sizeof(path)) == 0);
    CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(sc.count == 1 && sc.events[0].trigger == 1);
    padrig_scenario_free(&sc);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"trigger\",\"axis\":\"RT\",\"value\":254.5}\n",
                         path, sizeof(path)) == 0);
    CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(sc.count == 1 && sc.events[0].trigger == 255);
    padrig_scenario_free(&sc);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"stick\",\"stick\":\"left\",\"x\":Infinity,\"y\":0}\n",
                         path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "finite") != NULL);
    unlink(path);

    CHECK(make_temp_with("# comment only\n\n", path, sizeof(path)) == 0);
    CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(sc.count == 0);
    padrig_scenario_free(&sc);
    unlink(path);

    CHECK(!padrig_scenario_load("padrig_definitely_missing_scenario.jsonl", &sc, err, sizeof(err)));
    CHECK(strstr(err, "cannot open") != NULL);

    /* Structural checks: a stray nested key must not shadow a real one. */
    CHECK(make_temp_with("{\"t\":0,\"op\":\"press\",\"extra\":{\"button\":\"B\"},\"button\":\"A\"}\n",
                         path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "nested") != NULL && strstr(err, "line 1") != NULL);
    unlink(path);

    CHECK(make_temp_with("GARBAGE{\"t\":0,\"op\":\"neutral\"}\n", path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "flat JSON object") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"neutral\"} JUNK\n", path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "after the JSON object") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"neutral\"}{\"t\":1,\"op\":\"neutral\"}\n",
                         path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "after the JSON object") != NULL);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"neutral\"\n", path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "unterminated") != NULL);
    unlink(path);

    /* Escaped quotes and braces inside string values are not structure. */
    CHECK(make_temp_with("{\"t\":0,\"op\":\"press\",\"button\":\"A\",\"note\":\"a \\\"b\\\" c\"}\n",
                         path, sizeof(path)) == 0);
    CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(sc.count == 1);
    padrig_scenario_free(&sc);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"press\",\"button\":\"A\",\"note\":\"{\\\"button\\\":\\\"B\\\"}\"}\n",
                         path, sizeof(path)) == 0);
    CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(sc.count == 1 && sc.events[0].button == PADRIG_BUTTON_A);
    padrig_scenario_free(&sc);
    unlink(path);

    CHECK(make_temp_with("{\"t\":0,\"op\":\"press\",\"button\":\"A\",\"tags\":[\"x\",\"y\"]}\n",
                         path, sizeof(path)) == 0);
    CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(sc.count == 1);
    padrig_scenario_free(&sc);
    unlink(path);

    /* Unsupported escapes fail closed rather than guessing a decoded value: \u
     * would spell "A" in strict JSON, but padrig must reject it, not invent it. */
    CHECK(make_temp_with("{\"t\":0,\"op\":\"press\",\"button\":\"\\u0041\"}\n",
                         path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    unlink(path);
    CHECK(make_temp_with("{\"t\":0,\"op\":\"ne\\utral\"}\n", path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    unlink(path);
    CHECK(make_temp_with("{\"t\":0,\"op\":\"press\",\"button\":\"A\\xB\"}\n",
                         path, sizeof(path)) == 0);
    CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
    unlink(path);

    /* An asymmetric escaped quote leaves a literal "button" inside a string value;
     * key extraction must still find the real top-level button, not the decoy. */
    CHECK(make_temp_with("{\"note\":\"\\\"button\":\"B\",\"op\":\"press\",\"button\":\"A\",\"t\":0.1}\n",
                         path, sizeof(path)) == 0);
    CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(sc.count == 1 && sc.events[0].button == PADRIG_BUTTON_A &&
          sc.events[0].type == PADRIG_EVENT_PRESS);
    padrig_scenario_free(&sc);
    unlink(path);

    CHECK(make_temp_with("{\"note\":\"\\\"op\":\"neutral\",\"op\":\"press\",\"button\":\"A\",\"t\":0}\n",
                         path, sizeof(path)) == 0);
    CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(sc.count == 1 && sc.events[0].type == PADRIG_EVENT_PRESS);
    padrig_scenario_free(&sc);
    unlink(path);

    /* An embedded NUL must not smuggle content past the trailing-garbage check. */
    {
        const char nul_tail[] = "{\"t\":0,\"op\":\"neutral\"}\0JUNK\n";
        CHECK(make_temp_bytes(nul_tail, sizeof(nul_tail) - 1, path, sizeof(path)) == 0);
        CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(strstr(err, "NUL") != NULL);
        unlink(path);
    }
    {
        const char nul_mid[] = "{\"t\":0,\0\"op\":\"neutral\"}\n";
        CHECK(make_temp_bytes(nul_mid, sizeof(nul_mid) - 1, path, sizeof(path)) == 0);
        CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(strstr(err, "NUL") != NULL);
        unlink(path);
    }
    {
        /* A pure-NUL file used to load as "0 events" because strlen saw nothing. */
        const char nul_only[] = "\0\0\0";
        CHECK(make_temp_bytes(nul_only, sizeof(nul_only) - 1, path, sizeof(path)) == 0);
        CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(strstr(err, "NUL") != NULL);
        unlink(path);
    }
    {
        /* A NUL exactly at the buffer edge (index 4094) dodged the length check
         * and let the bytes after it parse as a fresh line. */
        char big[4096 + 64];
        memset(big, 'x', 4094);
        big[4094] = '\0';
        memcpy(big + 4095, "{\"t\":0,\"op\":\"neutral\"}\n", 23);
        CHECK(make_temp_bytes(big, 4095 + 23, path, sizeof(path)) == 0);
        CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(strstr(err, "NUL") != NULL);
        unlink(path);
    }
    {
        /* A UTF-8 BOM prefix (Windows Notepad/PowerShell) is encoding, not content. */
        const char bom[] = "\xEF\xBB\xBF{\"t\":0,\"op\":\"connect\",\"index\":0}\n";
        CHECK(make_temp_bytes(bom, sizeof(bom) - 1, path, sizeof(path)) == 0);
        CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(sc.count == 1);
        padrig_scenario_free(&sc);
        unlink(path);
    }
    {
        /* A BOM must not shrink the content cap: 4094 content bytes still loads. */
        char big[4096 + 64];
        size_t off = 3;
        memcpy(big, "\xEF\xBB\xBF", 3);
        memcpy(big + off, "{\"t\":0,\"op\":\"neutral\"}", 22); off += 22;
        memset(big + off, ' ', 4094 - 22); off += 4094 - 22;
        big[off++] = '\n';
        CHECK(make_temp_bytes(big, off, path, sizeof(path)) == 0);
        CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(sc.count == 1);
        padrig_scenario_free(&sc);
        unlink(path);
    }
    {
        /* Same budget with a CRLF ending: the CR is encoding, not content, so a
         * max-content BOM+CRLF line loads just like the LF one above. */
        char big[4096 + 64];
        size_t off = 3;
        memcpy(big, "\xEF\xBB\xBF", 3);
        memcpy(big + off, "{\"t\":0,\"op\":\"neutral\"}", 22); off += 22;
        memset(big + off, ' ', 4094 - 22); off += 4094 - 22;
        big[off++] = '\r';
        big[off++] = '\n';
        CHECK(make_temp_bytes(big, off, path, sizeof(path)) == 0);
        CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(sc.count == 1);
        padrig_scenario_free(&sc);
        unlink(path);
    }
    {
        /* Over-cap content behind a BOM reports "line too long", not a truncated
         * "unterminated JSON object". */
        char big[4096 + 64];
        size_t off = 3;
        memcpy(big, "\xEF\xBB\xBF", 3);
        memset(big + off, 'x', 4095); off += 4095;
        CHECK(make_temp_bytes(big, off, path, sizeof(path)) == 0);
        CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(strstr(err, "line too long") != NULL);
        unlink(path);
    }
    {
        /* The cap used to be disabled by a BOM, letting a glued second event on
         * the same physical line load as if it were a separate event. */
        char big[4096 + 64];
        size_t off = 3;
        memcpy(big, "\xEF\xBB\xBF", 3);
        memcpy(big + off, "{\"t\":0,\"op\":\"neutral\"}", 22); off += 22;
        memset(big + off, ' ', 4092 - 22); off += 4092 - 22;
        memcpy(big + off, "{\"t\":1,\"op\":\"neutral\"}\n", 23); off += 23;
        CHECK(make_temp_bytes(big, off, path, sizeof(path)) == 0);
        CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(strstr(err, "line too long") != NULL);
        unlink(path);
    }
    {
        /* Without a BOM the same over-cap line is rejected identically. */
        char big[4096 + 64];
        memset(big, 'x', 4095);
        CHECK(make_temp_bytes(big, 4095, path, sizeof(path)) == 0);
        CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(strstr(err, "line too long") != NULL);
        unlink(path);
    }
    {
        /* CRLF is a line ending, not content: a CRLF file loads every event on every
         * platform (binary read + normalize), not just where text mode collapses it. */
        const char crlf[] = "{\"t\":0,\"op\":\"neutral\"}\r\n{\"t\":1,\"op\":\"press\",\"button\":\"A\"}\r\n";
        CHECK(make_temp_bytes(crlf, sizeof(crlf) - 1, path, sizeof(path)) == 0);
        CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(sc.count == 2);
        padrig_scenario_free(&sc);
        unlink(path);
    }
    {
        /* A CRLF ending must not shrink the content budget: 4094 content bytes plus
         * CRLF loads, one content byte past the cap is still rejected. */
        char big[4096 + 64];
        const char pre[] = "{\"t\":0,\"op\":\"neutral\",\"note\":\"";
        size_t plen = strlen(pre);
        memcpy(big, pre, plen);
        memset(big + plen, 'A', 4094 - plen - 2);
        memcpy(big + 4094 - 2, "\"}", 2);
        big[4094] = '\r'; big[4095] = '\n';
        CHECK(make_temp_bytes(big, 4096, path, sizeof(path)) == 0);
        CHECK(padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(sc.count == 1);
        padrig_scenario_free(&sc);
        unlink(path);
        big[4094] = 'A'; big[4095] = '\r'; big[4096] = '\n';
        CHECK(make_temp_bytes(big, 4097, path, sizeof(path)) == 0);
        CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(strstr(err, "line too long") != NULL);
        unlink(path);
    }
    {
        /* A stray 0x1A is a control byte, not EOF: binary mode must not silently drop
         * the rest of the file the way Windows text mode used to truncate it. */
        const char sub[] = "{\"t\":0,\"op\":\"neutral\"}\n\x1a{\"t\":1,\"op\":\"press\",\"button\":\"A\"}\n";
        CHECK(make_temp_bytes(sub, sizeof(sub) - 1, path, sizeof(path)) == 0);
        CHECK(!padrig_scenario_load(path, &sc, err, sizeof(err)));
        CHECK(strstr(err, "line 2") != NULL);
        unlink(path);
    }
    {
        /* A malformed UTF-8 path fails closed with a real diagnostic, not errno 0
         * ("No error"). Raw 0xFF never survives wmain, so call the loader directly. */
        char badpath[] = {'a', (char)0xff, '.', 'j', 's', 'o', 'n', 'l', '\0'};
        CHECK(!padrig_scenario_load(badpath, &sc, err, sizeof(err)));
        CHECK(strstr(err, "cannot open") != NULL);
        CHECK(strstr(err, "No error") == NULL);
    }
}

static void test_scenario_apply(void) {
    padrig_device_t dev;
    padrig_device_init(&dev, 0);
    padrig_event_t ev;
    bool emit = false;
    memset(&ev, 0, sizeof(ev));

    ev.type = PADRIG_EVENT_CONNECT; ev.index = 3; ev.time_s = 0.0;
    padrig_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.connected && dev.index == 3 && !emit);

    ev.type = PADRIG_EVENT_PRESS; ev.button = PADRIG_BUTTON_A;
    padrig_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.buttons == 0x1000U && emit);

    ev.type = PADRIG_EVENT_RELEASE; ev.button = PADRIG_BUTTON_A;
    padrig_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.buttons == 0 && emit);

    ev.type = PADRIG_EVENT_BUTTON; ev.button = PADRIG_BUTTON_B; ev.pressed = true;
    padrig_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.buttons == 0x2000U && emit);

    ev.type = PADRIG_EVENT_TRIGGER; ev.right = true; ev.trigger = 200;
    padrig_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.right_trigger == 200 && emit);

    ev.type = PADRIG_EVENT_STICK; ev.right = false; ev.x = -1.0; ev.y = 1.0;
    padrig_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.left_x == -32768 && dev.state.left_y == 32767 && emit);

    ev.type = PADRIG_EVENT_NEUTRAL;
    padrig_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.buttons == 0 && dev.state.right_trigger == 0 && dev.state.left_x == 0 && emit);

    ev.type = PADRIG_EVENT_PRESS; ev.button = PADRIG_BUTTON_X;
    padrig_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.buttons == 0x4000U);
    ev.type = PADRIG_EVENT_DISCONNECT;
    padrig_scenario_apply(&ev, &dev, &emit);
    CHECK(!dev.connected && dev.state.buttons == 0);

    ev.type = PADRIG_EVENT_PRESS; ev.button = PADRIG_BUTTON_A;
    padrig_scenario_apply(&ev, &dev, &emit);
    CHECK(dev.state.buttons == 0); /* updates after disconnect do not change state */
}

static void test_backends(void) {
    CHECK(padrig_backend_count() >= 7);
    int saw_inject = 0, saw_jsonl = 0, saw_udp = 0, saw_iohid = 0, saw_ojd = 0, saw_vigem = 0;
    for (size_t i = 0; i < padrig_backend_count(); i++) {
        const padrig_backend_info_t *info = padrig_backend_info(i);
        CHECK(info && info->name && info->summary && info->spec_example);
        if (!info) continue;
        if (strcmp(info->name, "inject") == 0) saw_inject = 1;
        if (strcmp(info->name, "jsonl") == 0) saw_jsonl = 1;
        if (strcmp(info->name, "udp") == 0) saw_udp = 1;
        if (strcmp(info->name, "iohid") == 0) saw_iohid = 1;
        if (strcmp(info->name, "ojd") == 0) saw_ojd = 1;
        if (strcmp(info->name, "vigem") == 0) saw_vigem = 1;
    }
    CHECK(saw_inject && saw_jsonl && saw_udp && saw_iohid && saw_ojd && saw_vigem);
    CHECK(padrig_backend_info(999) == NULL);

    char err[512];
    padrig_backend_t *b = padrig_backend_open("null", err, sizeof(err));
    CHECK(b != NULL);
    padrig_device_t dev;
    padrig_device_init(&dev, 0);
    CHECK(padrig_backend_connect(b, 0.0, &dev) == 0);
    CHECK(padrig_backend_update(b, 0.1, &dev) == 0);
    CHECK(padrig_backend_disconnect(b, 0.2, &dev) == 0);
    padrig_backend_close(b);

    CHECK(padrig_backend_open("bogus", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "unknown backend \"bogus\"") != NULL);
    CHECK(padrig_backend_open(":bogus", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "missing a name") != NULL);
    CHECK(padrig_backend_open("", err, sizeof(err)) == NULL);
    CHECK(padrig_backend_open("udp", err, sizeof(err)) == NULL);
    CHECK(padrig_backend_open("udp:127.0.0.1", err, sizeof(err)) == NULL);
    /* Out-of-range ports must fail identically on every platform (Windows used
     * to silently truncate them to a different port). */
    CHECK(padrig_backend_open("udp:127.0.0.1:0", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "invalid port") != NULL);
    CHECK(padrig_backend_open("udp:127.0.0.1:65536", err, sizeof(err)) == NULL);
    CHECK(padrig_backend_open("udp:127.0.0.1:99999", err, sizeof(err)) == NULL);
    CHECK(padrig_backend_open("udp:127.0.0.1:-1", err, sizeof(err)) == NULL);
    CHECK(padrig_backend_open("udp:127.0.0.1:abc", err, sizeof(err)) == NULL);
    CHECK(padrig_backend_open("udp:[::1]", err, sizeof(err)) == NULL);
    b = padrig_backend_open("udp:127.0.0.1:65535", err, sizeof(err));
    CHECK(b != NULL);
    if (b) padrig_backend_close(b);
    CHECK(padrig_backend_open("inject", err, sizeof(err)) == NULL);
    CHECK(padrig_backend_open("inject:padrig_no_such_socket.sock", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "cannot connect") != NULL);
    CHECK(padrig_backend_open("iohid:unexpected", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "takes no argument") != NULL);
    CHECK(padrig_backend_open("vigem:unexpected", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "takes no argument") != NULL);

    /* jsonl backend writes exact wire lines */
    char outpath[] = PADRIG_TEST_TMP "padrig_jsonl_out_XXXXXX";
    int fd = mkstemp(outpath);
    CHECK(fd >= 0);
    if (fd >= 0) close(fd);
    char spec[256];
    snprintf(spec, sizeof(spec), "jsonl:%s", outpath);
    b = padrig_backend_open(spec, err, sizeof(err));
    CHECK(b != NULL);
    if (b) {
        padrig_device_connect(&dev, true);
        CHECK(padrig_backend_connect(b, 0.0, &dev) == 0);
        padrig_device_set_button(&dev, PADRIG_BUTTON_A, true);
        CHECK(padrig_backend_update(b, 0.5, &dev) == 0);
        padrig_device_connect(&dev, false);
        CHECK(padrig_backend_disconnect(b, 1.0, &dev) == 0);
        padrig_backend_close(b);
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
    char dumppath[] = PADRIG_TEST_TMP "padrig_dump_out_XXXXXX";
    fd = mkstemp(dumppath);
    CHECK(fd >= 0);
    if (fd >= 0) close(fd);
    snprintf(spec, sizeof(spec), "dump:%s", dumppath);
    b = padrig_backend_open(spec, err, sizeof(err));
    CHECK(b != NULL);
    if (b) {
        padrig_device_init(&dev, 0);
        padrig_device_connect(&dev, true);
        CHECK(padrig_backend_connect(b, 0.0, &dev) == 0);
        padrig_device_set_button(&dev, PADRIG_BUTTON_A, true);
        CHECK(padrig_backend_update(b, 0.1, &dev) == 0);
        padrig_device_set_button(&dev, PADRIG_BUTTON_A, false);
        CHECK(padrig_backend_update(b, 0.2, &dev) == 0);
        padrig_device_connect(&dev, false);
        CHECK(padrig_backend_disconnect(b, 0.3, &dev) == 0);
        padrig_backend_close(b);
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

/* Reads one newline-terminated wire line from a stream socket (inject framing). */
static int recv_until_newline(padrig_socket_t s, char *buf, size_t cap) {
    size_t off = 0;
    while (off + 1 < cap) {
        int r = (int)recv(s, buf + off, 1, 0);
        if (r <= 0) return -1;
        if (buf[off] == '\n') { buf[off + 1] = '\0'; return (int)(off + 1); }
        off += (size_t)r;
    }
    return -1;
}

/* UDP loopback round-trip: exercises getaddrinfo->connect->send->close on both stacks. */
static void test_udp_loopback(void) {
    char err[512], spec[64], line[512];
    CHECK(padrig_socket_startup() == 0);
    padrig_socket_t rx = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(rx != PADRIG_SOCKET_INVALID);
    if (rx == PADRIG_SOCKET_INVALID) { padrig_socket_cleanup(); return; }
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    a.sin_port = 0;
    CHECK(bind(rx, (struct sockaddr *)&a, (socklen_t)sizeof(a)) == 0);
    socklen_t alen = (socklen_t)sizeof(a);
    CHECK(getsockname(rx, (struct sockaddr *)&a, &alen) == 0);
#ifdef _WIN32
    DWORD tv = 3000; /* ms; a broken send path fails loudly instead of hanging */
#else
    struct timeval tv = {3, 0};
#endif
    CHECK(setsockopt(rx, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, (socklen_t)sizeof(tv)) == 0);
    snprintf(spec, sizeof(spec), "udp:127.0.0.1:%u", (unsigned)ntohs(a.sin_port));
    padrig_backend_t *b = padrig_backend_open(spec, err, sizeof(err));
    CHECK(b != NULL);
    if (b) {
        const char *conn = "{\"action\":\"gpd_connect\",\"index\":0}";
        const char *disc = "{\"action\":\"gpd_disconnect\",\"index\":0}";
        const char *upd = "{\"action\":\"gpd_update\",\"index\":0,\"buttons\":4096,";
        padrig_device_t dev;
        padrig_device_init(&dev, 0);
        padrig_device_connect(&dev, true);
        CHECK(padrig_backend_connect(b, 0.0, &dev) == 0);
        int r = (int)recv(rx, line, sizeof(line), 0);
        CHECK(r == (int)strlen(conn));
        CHECK(r > 0 && memcmp(line, conn, (size_t)r) == 0);
        padrig_device_set_button(&dev, PADRIG_BUTTON_A, true);
        CHECK(padrig_backend_update(b, 0.1, &dev) == 0);
        r = (int)recv(rx, line, sizeof(line), 0);
        CHECK(r >= (int)strlen(upd));
        CHECK(r > 0 && strncmp(line, upd, strlen(upd)) == 0);
        padrig_device_connect(&dev, false);
        CHECK(padrig_backend_disconnect(b, 0.2, &dev) == 0);
        r = (int)recv(rx, line, sizeof(line), 0);
        CHECK(r == (int)strlen(disc));
        CHECK(r > 0 && memcmp(line, disc, (size_t)r) == 0);
        padrig_backend_close(b); /* closesocket + WSACleanup on Windows */
    }
    padrig_socket_close(rx);
    padrig_socket_cleanup();
}

/* Same round-trip over IPv6 loopback; skipped on hosts without an IPv6 stack. */
static void test_udp_loopback_ipv6(void) {
    char err[512], spec[64], line[512];
    CHECK(padrig_socket_startup() == 0);
    padrig_socket_t rx = socket(AF_INET6, SOCK_DGRAM, 0);
    if (rx == PADRIG_SOCKET_INVALID) { padrig_socket_cleanup(); return; }
    struct sockaddr_in6 a;
    memset(&a, 0, sizeof(a));
    a.sin6_family = AF_INET6;
    inet_pton(AF_INET6, "::1", &a.sin6_addr);
    a.sin6_port = 0;
    CHECK(bind(rx, (struct sockaddr *)&a, (socklen_t)sizeof(a)) == 0);
    socklen_t alen = (socklen_t)sizeof(a);
    CHECK(getsockname(rx, (struct sockaddr *)&a, &alen) == 0);
#ifdef _WIN32
    DWORD tv = 3000;
#else
    struct timeval tv = {3, 0};
#endif
    CHECK(setsockopt(rx, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, (socklen_t)sizeof(tv)) == 0);
    snprintf(spec, sizeof(spec), "udp:[::1]:%u", (unsigned)ntohs(a.sin6_port));
    padrig_backend_t *b = padrig_backend_open(spec, err, sizeof(err));
    CHECK(b != NULL);
    if (b) {
        const char *conn = "{\"action\":\"gpd_connect\",\"index\":0}";
        padrig_device_t dev;
        padrig_device_init(&dev, 0);
        padrig_device_connect(&dev, true);
        CHECK(padrig_backend_connect(b, 0.0, &dev) == 0);
        int r = (int)recv(rx, line, sizeof(line), 0);
        CHECK(r == (int)strlen(conn));
        CHECK(r > 0 && memcmp(line, conn, (size_t)r) == 0);
        padrig_backend_close(b);
    }
    padrig_socket_close(rx);
    padrig_socket_cleanup();
}

/* inject round-trip over AF_UNIX (POSIX and Win10 1803+), exact newline framing. */
static void test_inject_loopback(void) {
    char path[] = PADRIG_TEST_TMP "padrig_inject_XXXXXX";
    char err[512], spec[300], line[512];
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    if (fd < 0) return;
    close(fd);
    unlink(path); /* bind needs a free name */
    CHECK(padrig_socket_startup() == 0);
    padrig_socket_t ls = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK(ls != PADRIG_SOCKET_INVALID);
    if (ls == PADRIG_SOCKET_INVALID) { padrig_socket_cleanup(); return; }
    struct sockaddr_un un;
    memset(&un, 0, sizeof(un));
    un.sun_family = AF_UNIX;
    snprintf(un.sun_path, sizeof(un.sun_path), "%s", path);
    CHECK(bind(ls, (struct sockaddr *)&un, (socklen_t)sizeof(un)) == 0);
    CHECK(listen(ls, 1) == 0);
    snprintf(spec, sizeof(spec), "inject:%s", path);
    padrig_backend_t *b = padrig_backend_open(spec, err, sizeof(err));
    CHECK(b != NULL); /* connect completes via the listen backlog */
    /* Only accept when the backend connected; otherwise accept would block forever
     * on an empty backlog and hang the test run. */
    padrig_socket_t peer = PADRIG_SOCKET_INVALID;
    if (b) {
        peer = accept(ls, NULL, NULL);
        CHECK(peer != PADRIG_SOCKET_INVALID);
    }
    if (b && peer != PADRIG_SOCKET_INVALID) {
#ifdef _WIN32
        DWORD tv = 3000;
#else
        struct timeval tv = {3, 0};
#endif
        CHECK(setsockopt(peer, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, (socklen_t)sizeof(tv)) == 0);
        padrig_device_t dev;
        padrig_device_init(&dev, 0);
        padrig_device_connect(&dev, true);
        CHECK(padrig_backend_connect(b, 0.0, &dev) == 0);
        CHECK(recv_until_newline(peer, line, sizeof(line)) > 0);
        CHECK(strcmp(line, "{\"action\":\"gpd_connect\",\"index\":0}\n") == 0);
        padrig_device_set_button(&dev, PADRIG_BUTTON_A, true);
        CHECK(padrig_backend_update(b, 0.1, &dev) == 0);
        CHECK(recv_until_newline(peer, line, sizeof(line)) > 0);
        CHECK(strncmp(line, "{\"action\":\"gpd_update\",\"index\":0,\"buttons\":4096,", 40) == 0);
        padrig_device_connect(&dev, false);
        CHECK(padrig_backend_disconnect(b, 0.2, &dev) == 0);
        CHECK(recv_until_newline(peer, line, sizeof(line)) > 0);
        CHECK(strcmp(line, "{\"action\":\"gpd_disconnect\",\"index\":0}\n") == 0);
    }
    if (b) padrig_backend_close(b);
    if (peer != PADRIG_SOCKET_INVALID) padrig_socket_close(peer);
    padrig_socket_close(ls);
    padrig_socket_cleanup();
    unlink(path);
}

static void test_sleep_ms(unsigned ms) {
#ifdef _WIN32
    Sleep(ms);
#else
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (long)(ms % 1000) * 1000;
    select(0, NULL, NULL, NULL, &tv);
#endif
}

/* A peer that closes mid-playback must surface as a write failure (rc!=0), not a
 * silent success. The first send after close can still land in the kernel buffer,
 * so retry until the reset propagates; a closed peer cannot absorb sends forever,
 * and the bound keeps a regression from hanging the suite. */
static void test_inject_peer_close(void) {
    char path[] = PADRIG_TEST_TMP "padrig_inject_close_XXXXXX";
    char err[512], spec[300], line[512];
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    if (fd < 0) return;
    close(fd);
    unlink(path);
    CHECK(padrig_socket_startup() == 0);
    padrig_socket_t ls = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK(ls != PADRIG_SOCKET_INVALID);
    if (ls == PADRIG_SOCKET_INVALID) { padrig_socket_cleanup(); return; }
    struct sockaddr_un un;
    memset(&un, 0, sizeof(un));
    un.sun_family = AF_UNIX;
    snprintf(un.sun_path, sizeof(un.sun_path), "%s", path);
    CHECK(bind(ls, (struct sockaddr *)&un, (socklen_t)sizeof(un)) == 0);
    CHECK(listen(ls, 1) == 0);
    snprintf(spec, sizeof(spec), "inject:%s", path);
    padrig_backend_t *b = padrig_backend_open(spec, err, sizeof(err));
    CHECK(b != NULL);
    padrig_socket_t peer = PADRIG_SOCKET_INVALID;
    if (b) {
        peer = accept(ls, NULL, NULL);
        CHECK(peer != PADRIG_SOCKET_INVALID);
    }
    if (b && peer != PADRIG_SOCKET_INVALID) {
        /* Bound the peer read like test_inject_loopback so a regression cannot hang
         * the suite on a blocking recv. */
#ifdef _WIN32
        DWORD tv = 3000;
#else
        struct timeval tv = {3, 0};
#endif
        CHECK(setsockopt(peer, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, (socklen_t)sizeof(tv)) == 0);
        padrig_device_t dev;
        padrig_device_init(&dev, 0);
        padrig_device_connect(&dev, true);
        CHECK(padrig_backend_connect(b, 0.0, &dev) == 0);
        CHECK(recv_until_newline(peer, line, sizeof(line)) > 0); /* gpd_connect */
        padrig_socket_close(peer);
        peer = PADRIG_SOCKET_INVALID;
        int failed = 0;
        for (int i = 0; i < 500 && !failed; ++i) {
            padrig_device_set_button(&dev, (padrig_button_t)(i % (int)PADRIG_BUTTON_COUNT), true);
            if (padrig_backend_update(b, 0.1 + i * 0.001, &dev) != 0) failed = 1;
            else test_sleep_ms(1);
        }
        CHECK(failed);
    }
    if (b) padrig_backend_close(b);
    if (peer != PADRIG_SOCKET_INVALID) padrig_socket_close(peer);
    padrig_socket_close(ls);
    padrig_socket_cleanup();
    unlink(path);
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

    padrig_ojd_sha256((const uint8_t *)"abc", 3, digest);
    bytes_to_hex(digest, sizeof(digest), hex);
    CHECK(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);

    padrig_ojd_sha256((const uint8_t *)"", 0, digest);
    bytes_to_hex(digest, sizeof(digest), hex);
    CHECK(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);

    /* Two-block message crossing the 56-byte padding boundary. */
    const char *sha_vec = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    padrig_ojd_sha256((const uint8_t *)sha_vec, strlen(sha_vec), digest);
    bytes_to_hex(digest, sizeof(digest), hex);
    CHECK(strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0);

    /* RFC 4231 test case 1. */
    uint8_t key20[20];
    memset(key20, 0x0b, sizeof(key20));
    padrig_ojd_hmac_sha256_hex(key20, sizeof(key20), (const uint8_t *)"Hi There", 8, out_hex);
    CHECK(strcmp(out_hex, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7") == 0);

    /* A 112-byte message streams through more than one full 64-byte block. */
    const char *sha_long =
        "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmno"
        "ijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
    padrig_ojd_sha256((const uint8_t *)sha_long, strlen(sha_long), digest);
    bytes_to_hex(digest, sizeof(digest), hex);
    CHECK(strcmp(hex, "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1") == 0);

    /* RFC 4231 test case 3: 20-byte key, 50-byte data. */
    uint8_t key_aa[20];
    memset(key_aa, 0xaa, sizeof(key_aa));
    uint8_t data_dd[50];
    memset(data_dd, 0xdd, sizeof(data_dd));
    padrig_ojd_hmac_sha256_hex(key_aa, sizeof(key_aa), data_dd, sizeof(data_dd), out_hex);
    CHECK(strcmp(out_hex, "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe") == 0);

    /* RFC 4231 test case 6: a 131-byte key exceeds the 64-byte block, so the key
     * is hashed before use (exercises the long-key path). */
    uint8_t key_long[131];
    memset(key_long, 0xaa, sizeof(key_long));
    const char *case6 = "Test Using Larger Than Block-Size Key - Hash Key First";
    padrig_ojd_hmac_sha256_hex(key_long, sizeof(key_long),
                             (const uint8_t *)case6, strlen(case6), out_hex);
    CHECK(strcmp(out_hex, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54") == 0);

    /* OJD token proof vector: key = SHA256(token), message uses empty origin/port lines. */
    padrig_ojd_sha256((const uint8_t *)"ojd_test_token", 14, digest);
    padrig_ojd_hmac_sha256_hex(digest, sizeof(digest),
                             (const uint8_t *)"OpenJoystickDriver endpoint hello 1\n"
                                               "dGVzdC1ub25jZQ\n\n\n",
                             53, out_hex);
    CHECK(strcmp(out_hex, "0f5e438473634c066b8d4e58b04b2c6c9b4e1092a85b8f115ab268c67249abe6") == 0);

    /* Frame serialization: button names, axis signs (padrig Y up, OJD Y down) and trigger scale. */
    padrig_device_t dev;
    padrig_device_init(&dev, 0);
    padrig_device_connect(&dev, true);
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_DPAD_UP, true));
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_L3, true));
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_LB, true));
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_GUIDE, true));
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_A, true));
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_B, true));
    padrig_device_set_trigger(&dev, false, 128);
    padrig_device_set_trigger(&dev, true, 255);
    padrig_device_set_stick(&dev, false, 0.5, 0.5);
    padrig_device_set_stick(&dev, true, -0.25, -0.5);
    char frame[768];
    int n = padrig_ojd_format_frame(&dev, frame, sizeof(frame));
    CHECK(n > 0);
    CHECK(strcmp(frame,
                 "{\"apiVersion\":\"openjoystickdriver/v1alpha6\",\"kind\":\"Frame\","
                 "\"buttons\":[\"LeftStickClick\",\"LeftShoulder\",\"Guide\","
                 "\"South\",\"East\"],\"dpad\":[\"DpadUp\"],"
                 "\"axes\":{\"LeftStickX\":0.5000,\"LeftStickY\":-0.5000,"
                 "\"RightStickX\":-0.2500,\"RightStickY\":0.5000,\"LeftTrigger\":0.5020,"
                 "\"RightTrigger\":1.0000}}") == 0);
    CHECK(n == (int)strlen(frame));
    CHECK(padrig_ojd_format_frame(&dev, frame, 16) == -1);

    /* All four D-pad directions travel in the dpad field, in bit order. */
    padrig_device_neutral(&dev);
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_DPAD_RIGHT, true));
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_DPAD_UP, true));
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_DPAD_LEFT, true));
    CHECK(padrig_device_set_button(&dev, PADRIG_BUTTON_DPAD_DOWN, true));
    n = padrig_ojd_format_frame(&dev, frame, sizeof(frame));
    CHECK(n > 0);
    CHECK(strstr(frame, "\"buttons\":[]") != NULL);
    CHECK(strstr(frame, "\"dpad\":[\"DpadUp\",\"DpadDown\",\"DpadLeft\",\"DpadRight\"]") != NULL);

    padrig_device_neutral(&dev);
    n = padrig_ojd_format_frame(&dev, frame, sizeof(frame));
    CHECK(n > 0);
    CHECK(strstr(frame, "\"buttons\":[]") != NULL);
    CHECK(strstr(frame, "\"dpad\":[]") != NULL);
    CHECK(strstr(frame, "\"LeftStickX\":0.0000") != NULL);
    CHECK(strstr(frame, "\"LeftStickY\":0.0000") != NULL);
    CHECK(strstr(frame, "\"RightTrigger\":0.0000") != NULL);
    CHECK(strstr(frame, "-0.0000") == NULL);
}

#ifndef _WIN32
static void test_ojd_config_errors(void) {
    char err[512];
    char saved_token[256];
    char saved_token_file[256];
    char saved_name[256];
    char saved_socket[256];
    const char *old_token = getenv("PADRIG_OJD_TOKEN");
    const char *old_token_file = getenv("PADRIG_OJD_TOKEN_FILE");
    const char *old_name = getenv("PADRIG_OJD_TOKEN_NAME");
    const char *old_socket = getenv("PADRIG_OJD_SOCKET");
    int had_token = old_token && strlen(old_token) < sizeof(saved_token);
    int had_token_file = old_token_file && strlen(old_token_file) < sizeof(saved_token_file);
    int had_name = old_name && strlen(old_name) < sizeof(saved_name);
    int had_socket = old_socket && strlen(old_socket) < sizeof(saved_socket);
    if (had_token) snprintf(saved_token, sizeof(saved_token), "%s", old_token);
    if (had_token_file) snprintf(saved_token_file, sizeof(saved_token_file), "%s", old_token_file);
    if (had_name) snprintf(saved_name, sizeof(saved_name), "%s", old_name);
    if (had_socket) snprintf(saved_socket, sizeof(saved_socket), "%s", old_socket);

    unsetenv("PADRIG_OJD_TOKEN");
    unsetenv("PADRIG_OJD_TOKEN_FILE");
    unsetenv("PADRIG_OJD_TOKEN_NAME");
    unsetenv("PADRIG_OJD_SOCKET");
    CHECK(padrig_backend_open("ojd", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "PADRIG_OJD_TOKEN") != NULL);

    setenv("PADRIG_OJD_TOKEN", "ojd_test_token", 1);
    CHECK(padrig_backend_open("ojd:bogus", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "unknown profile") != NULL);
    CHECK(padrig_backend_open("ojd:", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "empty") != NULL);

    setenv("PADRIG_OJD_TOKEN_NAME", "bad name", 1);
    CHECK(padrig_backend_open("ojd", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "PADRIG_OJD_TOKEN_NAME") != NULL);
    unsetenv("PADRIG_OJD_TOKEN_NAME");

    /* A valid configuration opens without touching the socket; playback connects later. */
    setenv("PADRIG_OJD_SOCKET", "/tmp/padrig_no_such_ojd_endpoint.sock", 1);
    padrig_backend_t *b = padrig_backend_open("ojd:generic", err, sizeof(err));
    CHECK(b != NULL);
    if (b) padrig_backend_close(b);
    b = padrig_backend_open("ojd:GameControllerCompatible", err, sizeof(err));
    CHECK(b != NULL);
    if (b) padrig_backend_close(b);

    /* The probe reports the missing socket and needs no token. */
    char probe_detail[512];
    CHECK(padrig_ojd_probe(probe_detail, sizeof(probe_detail)) == -1);
    CHECK(strstr(probe_detail, "padrig_no_such_ojd_endpoint.sock") != NULL);

    /* A 0600 token file (mkstemp's default mode) replaces the environment token. */
    char token_path[256];
    CHECK(make_temp_with("ojd_test_token\n", token_path, sizeof(token_path)) == 0);
    unsetenv("PADRIG_OJD_TOKEN");
    setenv("PADRIG_OJD_TOKEN_FILE", token_path, 1);
    b = padrig_backend_open("ojd", err, sizeof(err));
    CHECK(b != NULL);
    if (b) padrig_backend_close(b);
    unlink(token_path);

    setenv("PADRIG_OJD_TOKEN_FILE", "/tmp/padrig_no_such_token_file", 1);
    CHECK(padrig_backend_open("ojd", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "PADRIG_OJD_TOKEN_FILE") != NULL);
    unsetenv("PADRIG_OJD_TOKEN_FILE");

    if (had_token) setenv("PADRIG_OJD_TOKEN", saved_token, 1); else unsetenv("PADRIG_OJD_TOKEN");
    if (had_token_file) setenv("PADRIG_OJD_TOKEN_FILE", saved_token_file, 1);
    else unsetenv("PADRIG_OJD_TOKEN_FILE");
    if (had_name) setenv("PADRIG_OJD_TOKEN_NAME", saved_name, 1); else unsetenv("PADRIG_OJD_TOKEN_NAME");
    if (had_socket) setenv("PADRIG_OJD_SOCKET", saved_socket, 1); else unsetenv("PADRIG_OJD_SOCKET");
}
#else
static void test_ojd_config_errors(void) {
    /* The Windows stub refuses every ojd spec; crypto and frame tests still run. */
    char err[512];
    CHECK(padrig_backend_open("ojd", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "only available on macOS/Linux") != NULL);
    CHECK(padrig_backend_open("ojd:generic", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "only available on macOS/Linux") != NULL);
    char detail[512];
    CHECK(padrig_ojd_probe(detail, sizeof(detail)) == -1);
    CHECK(strstr(detail, "only available on macOS/Linux") != NULL);
}
#endif

int main(void) {
    test_buttons();
    test_remap();
    test_device_state();
    test_axis_conversion();
    test_json();
    test_event_format_json();
    test_locale_independence();
    test_scenario_load_examples();
    test_scenario_errors();
    test_scenario_apply();
    test_backends();
    test_udp_loopback();
    test_udp_loopback_ipv6();
    test_inject_loopback();
    test_inject_peer_close();
    test_ojd_crypto_and_frame();
    test_ojd_config_errors();
    if (g_failures == 0) {
        printf("test_padrig: all %d checks passed\n", g_checks);
        return 0;
    }
    fprintf(stderr, "test_padrig: %d of %d checks FAILED\n", g_failures, g_checks);
    return 1;
}
