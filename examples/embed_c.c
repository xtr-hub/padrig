/* embed_c.c — minimal C embedding: load, remap, and play a scenario. */
#include "vpad/vpad.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    const char *scenario = argc > 1 ? argv[1] : "examples/press_a.jsonl";
    const char *remap_spec = argc > 2 ? argv[2] : "A=B,B=A";
    char err[512];

    vpad_scenario_t sc;
    if (!vpad_scenario_load(scenario, &sc, err, sizeof(err))) {
        fprintf(stderr, "load: %s\n", err);
        return 1;
    }
    vpad_remap_t remap;
    if (!vpad_remap_parse(&remap, remap_spec, err, sizeof(err))) {
        fprintf(stderr, "remap: %s\n", err);
        vpad_scenario_free(&sc);
        return 1;
    }
    vpad_backend_t *backend = vpad_backend_open("jsonl", err, sizeof(err));
    if (!backend) {
        fprintf(stderr, "backend: %s\n", err);
        vpad_scenario_free(&sc);
        return 1;
    }

    vpad_device_t dev;
    vpad_device_init(&dev, 0);
    int rc = 0;
    for (size_t i = 0; i < sc.count && rc == 0; i++) {
        vpad_event_t ev = sc.events[i];
        if (!vpad_remap_apply_event(&remap, &ev)) {
            rc = -1;
            break;
        }
        bool emit = false;
        vpad_scenario_apply(&ev, &dev, &emit);
        switch (ev.type) {
            case VPAD_EVENT_CONNECT:
                rc = vpad_backend_connect(backend, ev.time_s, &dev);
                break;
            case VPAD_EVENT_DISCONNECT:
                rc = vpad_backend_disconnect(backend, ev.time_s, &dev);
                break;
            case VPAD_EVENT_PRESS:
            case VPAD_EVENT_RELEASE:
            case VPAD_EVENT_BUTTON:
            case VPAD_EVENT_TRIGGER:
            case VPAD_EVENT_STICK:
            case VPAD_EVENT_NEUTRAL:
                if (emit && dev.connected) {
                    rc = vpad_backend_update(backend, ev.time_s, &dev);
                }
                break;
        }
    }

    vpad_backend_close(backend);
    vpad_scenario_free(&sc);
    return rc == 0 ? 0 : 1;
}
