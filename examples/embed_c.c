/* embed_c.c — minimal C embedding: load, remap, and play a scenario. */
#include "padrig/padrig.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    const char *scenario = argc > 1 ? argv[1] : "examples/press_a.jsonl";
    const char *remap_spec = argc > 2 ? argv[2] : "A=B,B=A";
    char err[512];

    padrig_scenario_t sc;
    if (!padrig_scenario_load(scenario, &sc, err, sizeof(err))) {
        fprintf(stderr, "load: %s\n", err);
        return 1;
    }
    padrig_remap_t remap;
    if (!padrig_remap_parse(&remap, remap_spec, err, sizeof(err))) {
        fprintf(stderr, "remap: %s\n", err);
        padrig_scenario_free(&sc);
        return 1;
    }
    padrig_backend_t *backend = padrig_backend_open("jsonl", err, sizeof(err));
    if (!backend) {
        fprintf(stderr, "backend: %s\n", err);
        padrig_scenario_free(&sc);
        return 1;
    }

    padrig_device_t dev;
    padrig_device_init(&dev, 0);
    int rc = 0;
    for (size_t i = 0; i < sc.count && rc == 0; i++) {
        padrig_event_t ev = sc.events[i];
        if (!padrig_remap_apply_event(&remap, &ev)) {
            rc = -1;
            break;
        }
        bool emit = false;
        padrig_scenario_apply(&ev, &dev, &emit);
        switch (ev.type) {
            case PADRIG_EVENT_CONNECT:
                rc = padrig_backend_connect(backend, ev.time_s, &dev);
                break;
            case PADRIG_EVENT_DISCONNECT:
                rc = padrig_backend_disconnect(backend, ev.time_s, &dev);
                break;
            case PADRIG_EVENT_PRESS:
            case PADRIG_EVENT_RELEASE:
            case PADRIG_EVENT_BUTTON:
            case PADRIG_EVENT_TRIGGER:
            case PADRIG_EVENT_STICK:
            case PADRIG_EVENT_NEUTRAL:
                if (emit && dev.connected) {
                    rc = padrig_backend_update(backend, ev.time_s, &dev);
                }
                break;
        }
    }

    padrig_backend_close(backend);
    padrig_scenario_free(&sc);
    return rc == 0 ? 0 : 1;
}
