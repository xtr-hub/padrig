#include "vpad/backend.h"
#include "vpad/gamepad.h"
#include "vpad/scenario.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_checks = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        ++g_checks;                                                                                \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static void test_buttons_and_names(void) {
    vpad_button_t b;
    CHECK(vpad_button_bit(VPAD_BUTTON_A) == 0x1000);
    CHECK(vpad_button_bit(VPAD_BUTTON_Y) == 0x8000);
    CHECK(strcmp(vpad_button_name(VPAD_BUTTON_LB), "LB") == 0);
    CHECK(vpad_button_from_name("a", &b) && b == VPAD_BUTTON_A);
    CHECK(vpad_button_from_name("Left_Shoulder", &b) && b == VPAD_BUTTON_LB);
    CHECK(vpad_button_from_name("dpad_up", &b) && b == VPAD_BUTTON_DPAD_UP);
    CHECK(vpad_button_from_name("Menu", &b) && b == VPAD_BUTTON_START);
    CHECK(!vpad_button_from_name("not-a-button", &b));
}

static void test_state_and_json(void) {
    vpad_device_t dev;
    vpad_device_init(&dev, 2);
    CHECK(dev.index == 2 && !dev.connected);

    vpad_device_connect(&dev, true);
    CHECK(vpad_device_set_button(&dev, VPAD_BUTTON_A, true));
    CHECK(vpad_device_set_button(&dev, VPAD_BUTTON_LB, true));
    CHECK(dev.state.buttons == 0x1100);
    vpad_device_set_trigger(&dev, false, 64);
    vpad_device_set_trigger(&dev, true, 255);
    vpad_device_set_stick(&dev, false, 0.75, -0.25);
    CHECK(dev.state.left_x == 24575);
    CHECK(dev.state.left_y == -8192);
    CHECK(vpad_axis_from_unit(1.0) == 32767);
    CHECK(vpad_axis_from_unit(-1.0) == -32768);
    CHECK(vpad_axis_from_unit(9.0) == 32767);
    CHECK(vpad_axis_from_unit(-9.0) == -32768);
    CHECK(fabs(vpad_axis_to_unit(-32768) + 1.0) < 1e-9);

    char buf[512];
    int n = vpad_device_format_gpd_update(&dev, buf, sizeof(buf));
    CHECK(n > 0);
    const char *expected =
        "{\"action\":\"gpd_update\",\"index\":2,\"buttons\":4352,"
        "\"left_trigger\":64,\"right_trigger\":255,"
        "\"left_thumb_x\":24575,\"left_thumb_y\":-8192,"
        "\"right_thumb_x\":0,\"right_thumb_y\":0}";
    CHECK(strcmp(buf, expected) == 0);
    CHECK(vpad_device_format_gpd_connect(&dev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"action\":\"gpd_connect\",\"index\":2}") == 0);
    CHECK(vpad_device_format_gpd_disconnect(&dev, buf, sizeof(buf)) > 0);
    CHECK(strcmp(buf, "{\"action\":\"gpd_disconnect\",\"index\":2}") == 0);
    CHECK(vpad_device_format_gpd_update(&dev, buf, 8) == -1);

    vpad_device_set_button(&dev, VPAD_BUTTON_A, false);
    CHECK(dev.state.buttons == 0x0100);
    vpad_device_connect(&dev, false);
    CHECK(!dev.connected);
    CHECK(dev.state.buttons == 0 && dev.state.left_trigger == 0 && dev.state.left_x == 0);

    vpad_device_connect(&dev, true);
    vpad_device_set_button(&dev, VPAD_BUTTON_B, true);
    vpad_device_neutral(&dev);
    CHECK(dev.state.buttons == 0 && dev.state.left_y == 0);
}

static void write_text(const char *path, const char *text) {
    FILE *fp = fopen(path, "w");
    CHECK(fp != NULL);
    fputs(text, fp);
    fclose(fp);
}

static void test_scenario_load_and_apply(void) {
    char path[] = "/tmp/vpad_test_XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);

    write_text(path,
               "# sample scenario\n"
               "{\"t\":0.0,\"op\":\"connect\",\"index\":1}\n"
               "{\"t\":0.1,\"op\":\"press\",\"button\":\"A\"}\n"
               "{\"t\":0.2,\"op\":\"release\",\"button\":\"A\"}\n"
               "{\"t\":0.3,\"op\":\"trigger\",\"axis\":\"RT\",\"value\":128}\n"
               "{\"t\":0.4,\"op\":\"stick\",\"stick\":\"right\",\"x\":-1.0,\"y\":0.5}\n"
               "{\"t\":0.5,\"op\":\"button\",\"button\":\"Start\",\"pressed\":true}\n"
               "{\"t\":0.6,\"op\":\"neutral\"}\n"
               "{\"t\":0.7,\"op\":\"disconnect\",\"index\":1}\n");

    vpad_scenario_t sc;
    char err[256];
    CHECK(vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(sc.count == 8);
    CHECK(sc.events[0].type == VPAD_EVENT_CONNECT && sc.events[0].index == 1);
    CHECK(sc.events[1].type == VPAD_EVENT_PRESS && sc.events[1].button == VPAD_BUTTON_A);
    CHECK(sc.events[3].type == VPAD_EVENT_TRIGGER && sc.events[3].right &&
          sc.events[3].trigger == 128);
    CHECK(sc.events[4].type == VPAD_EVENT_STICK && sc.events[4].right);
    CHECK(sc.events[5].type == VPAD_EVENT_BUTTON && sc.events[5].pressed);

    vpad_device_t dev;
    vpad_device_init(&dev, 0);
    bool emit = false;
    vpad_scenario_apply(&sc.events[0], &dev, &emit);
    CHECK(dev.connected && !emit && dev.index == 1);
    vpad_scenario_apply(&sc.events[1], &dev, &emit);
    CHECK(emit && dev.state.buttons == 0x1000);
    vpad_scenario_apply(&sc.events[2], &dev, &emit);
    CHECK(dev.state.buttons == 0);
    vpad_scenario_apply(&sc.events[3], &dev, &emit);
    CHECK(dev.state.right_trigger == 128);
    vpad_scenario_apply(&sc.events[4], &dev, &emit);
    CHECK(dev.state.right_x == -32768 && dev.state.right_y == 16384);
    vpad_scenario_apply(&sc.events[5], &dev, &emit);
    CHECK(dev.state.buttons == 0x0010);
    vpad_scenario_apply(&sc.events[6], &dev, &emit);
    CHECK(dev.state.buttons == 0 && dev.state.right_trigger == 0);
    vpad_scenario_apply(&sc.events[7], &dev, &emit);
    CHECK(!dev.connected && !emit);

    vpad_scenario_free(&sc);

    /* Invalid: backwards timestamp */
    write_text(path, "{\"t\":0.5,\"op\":\"connect\"}\n{\"t\":0.4,\"op\":\"neutral\"}\n");
    CHECK(!vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "goes backwards") != NULL);

    /* Invalid: unknown button */
    write_text(path, "{\"t\":0.0,\"op\":\"press\",\"button\":\"Bogus\"}\n");
    CHECK(!vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "unknown button") != NULL);

    /* Invalid: trigger out of range */
    write_text(path, "{\"t\":0.0,\"op\":\"trigger\",\"axis\":\"LT\",\"value\":300}\n");
    CHECK(!vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "0..255") != NULL);

    /* Invalid: unknown op */
    write_text(path, "{\"t\":0.0,\"op\":\"jump\"}\n");
    CHECK(!vpad_scenario_load(path, &sc, err, sizeof(err)));
    CHECK(strstr(err, "unknown op") != NULL);

    unlink(path);
}

static void test_backends(void) {
    CHECK(vpad_backend_count() >= 5);
    char err[256];
    vpad_backend_t *b = vpad_backend_open("null", err, sizeof(err));
    CHECK(b != NULL);
    vpad_device_t dev;
    vpad_device_init(&dev, 0);
    vpad_device_connect(&dev, true);
    CHECK(vpad_backend_connect(b, 0.0, &dev) == 0);
    CHECK(vpad_backend_update(b, 0.1, &dev) == 0);
    CHECK(vpad_backend_disconnect(b, 0.2, &dev) == 0);
    vpad_backend_close(b);

    CHECK(vpad_backend_open("does-not-exist", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "unknown backend") != NULL);
    CHECK(vpad_backend_open("udp", err, sizeof(err)) == NULL);
    CHECK(strstr(err, "host:port") != NULL);
}

int main(void) {
    test_buttons_and_names();
    test_state_and_json();
    test_scenario_load_and_apply();
    test_backends();
    printf("ok: %d checks passed\n", g_checks);
    return 0;
}
