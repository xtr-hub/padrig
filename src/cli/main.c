#include "vpad/backend.h"
#include "vpad/gamepad.h"
#include "vpad/scenario.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define VPAD_VERSION "0.1.0"

typedef struct {
    size_t updates;
    size_t button_edges;
} run_stats_t;

static void print_usage(FILE *out) {
    fprintf(out,
            "vpad %s — virtual gamepad scenario player\n"
            "\n"
            "USAGE:\n"
            "  vpad <command> [options]\n"
            "\n"
            "COMMANDS:\n"
            "  play --scenario FILE [--backend SPEC] [--realtime] [--speed F] [--loop N] [--quiet]\n"
            "  validate --scenario FILE\n"
            "  demo [--backend SPEC] [--realtime] [--speed F] [--loop N] [--quiet]\n"
            "  backends\n"
            "  doctor\n"
            "  version\n"
            "  help\n"
            "\n"
            "BACKEND SPECS:\n"
            "  dump[:path]       human-readable trace (default: stdout)\n"
            "  jsonl[:path]      protocol JSON lines\n"
            "  udp:host:port     protocol JSON datagrams over UDP\n"
            "  iohid             experimental macOS IOHIDUserDevice\n"
            "  null              discard events\n",
            VPAD_VERSION);
}

static int parse_double(const char *text, double *out) {
    if (!text || !*text) return 0;
    errno = 0;
    char *end = NULL;
    double v = strtod(text, &end);
    if (errno != 0 || end == text || *end != '\0' || !isfinite(v)) return 0;
    *out = v;
    return 1;
}

static int parse_size(const char *text, size_t *out) {
    if (!text || !*text) return 0;
    errno = 0;
    char *end = NULL;
    long long v = strtoll(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || v <= 0) return 0;
    *out = (size_t)v;
    return 1;
}

static double monotonic_seconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_seconds(double seconds) {
    if (seconds <= 0.0) return;
    struct timespec req;
    req.tv_sec = (time_t)seconds;
    req.tv_nsec = (long)((seconds - (double)req.tv_sec) * 1e9);
    if (req.tv_nsec < 0) req.tv_nsec = 0;
    while (nanosleep(&req, &req) != 0 && errno == EINTR) {
    }
}

static unsigned popcount16(uint16_t value) {
    unsigned count = 0;
    while (value) {
        value = (uint16_t)(value & (uint16_t)(value - 1));
        ++count;
    }
    return count;
}

static int execute_scenario(const vpad_scenario_t *scenario, vpad_backend_t *backend, bool realtime,
                            double speed, bool quiet, run_stats_t *stats) {
    vpad_device_t device;
    vpad_device_init(&device, 0);
    uint16_t previous_buttons = 0;
    double start = monotonic_seconds();
    (void)quiet;

    for (size_t i = 0; i < scenario->count; ++i) {
        const vpad_event_t *ev = &scenario->events[i];
        if (realtime) {
            double target = ev->time_s / speed;
            double elapsed = monotonic_seconds() - start;
            if (target > elapsed) sleep_seconds(target - elapsed);
        }

        bool emit_update = false;
        vpad_scenario_apply(ev, &device, &emit_update);
        if (ev->type == VPAD_EVENT_CONNECT) {
            if (vpad_backend_connect(backend, ev->time_s, &device) != 0) {
                fprintf(stderr, "vpad: backend connect failed at t=%.3fs\n", ev->time_s);
                return 1;
            }
            previous_buttons = device.state.buttons;
        } else if (ev->type == VPAD_EVENT_DISCONNECT) {
            if (vpad_backend_disconnect(backend, ev->time_s, &device) != 0) {
                fprintf(stderr, "vpad: backend disconnect failed at t=%.3fs\n", ev->time_s);
                return 1;
            }
            previous_buttons = 0;
        } else if (emit_update && device.connected) {
            uint16_t diff = (uint16_t)(previous_buttons ^ device.state.buttons);
            if (stats) stats->button_edges += popcount16(diff);
            if (stats) stats->updates++;
            if (vpad_backend_update(backend, ev->time_s, &device) != 0) {
                fprintf(stderr, "vpad: backend update failed at t=%.3fs\n", ev->time_s);
                return 1;
            }
            previous_buttons = device.state.buttons;
        }
    }
    return 0;
}

static bool build_demo_scenario(vpad_scenario_t *s) {
    vpad_event_t ev;
#define PUSH(ev_)                                                                                  \
    do {                                                                                           \
        if (!vpad_scenario_push(s, &(ev_))) return false;                                          \
    } while (0)

    memset(&ev, 0, sizeof(ev));
    ev.time_s = 0.00;
    ev.type = VPAD_EVENT_CONNECT;
    ev.index = 0;
    PUSH(ev);

    ev.time_s = 0.05;
    ev.type = VPAD_EVENT_NEUTRAL;
    PUSH(ev);

    ev.time_s = 0.15;
    ev.type = VPAD_EVENT_PRESS;
    ev.button = VPAD_BUTTON_A;
    PUSH(ev);

    ev.time_s = 0.30;
    ev.type = VPAD_EVENT_RELEASE;
    ev.button = VPAD_BUTTON_A;
    PUSH(ev);

    ev.time_s = 0.40;
    ev.type = VPAD_EVENT_PRESS;
    ev.button = VPAD_BUTTON_B;
    PUSH(ev);

    ev.time_s = 0.55;
    ev.type = VPAD_EVENT_RELEASE;
    ev.button = VPAD_BUTTON_B;
    PUSH(ev);

    ev.time_s = 0.65;
    ev.type = VPAD_EVENT_TRIGGER;
    ev.right = false;
    ev.trigger = 128;
    PUSH(ev);

    ev.time_s = 0.75;
    ev.type = VPAD_EVENT_STICK;
    ev.right = false;
    ev.x = 0.75;
    ev.y = -0.25;
    PUSH(ev);

    ev.time_s = 0.90;
    ev.type = VPAD_EVENT_NEUTRAL;
    PUSH(ev);

    ev.time_s = 1.00;
    ev.type = VPAD_EVENT_DISCONNECT;
    ev.index = 0;
    PUSH(ev);
#undef PUSH
    return true;
}

typedef struct {
    const char *scenario_path;
    const char *backend_spec;
    bool realtime;
    bool quiet;
    bool use_demo;
    double speed;
    size_t loops;
} play_options_t;

static int parse_play_options(int argc, char **argv, int start, play_options_t *opt) {
    memset(opt, 0, sizeof(*opt));
    opt->backend_spec = "dump";
    opt->speed = 1.0;
    opt->loops = 1;
    for (int i = start; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "--scenario") == 0) {
            if (++i >= argc) {
                fprintf(stderr, "vpad: --scenario needs a path\n");
                return 0;
            }
            opt->scenario_path = argv[i];
        } else if (strcmp(arg, "--backend") == 0) {
            if (++i >= argc) {
                fprintf(stderr, "vpad: --backend needs a spec\n");
                return 0;
            }
            opt->backend_spec = argv[i];
        } else if (strcmp(arg, "--speed") == 0) {
            if (++i >= argc || !parse_double(argv[i], &opt->speed) || opt->speed <= 0.0) {
                fprintf(stderr, "vpad: --speed needs a positive number\n");
                return 0;
            }
        } else if (strcmp(arg, "--loop") == 0) {
            if (++i >= argc || !parse_size(argv[i], &opt->loops)) {
                fprintf(stderr, "vpad: --loop needs a positive integer\n");
                return 0;
            }
        } else if (strcmp(arg, "--realtime") == 0) {
            opt->realtime = true;
        } else if (strcmp(arg, "--quiet") == 0) {
            opt->quiet = true;
        } else if (strcmp(arg, "--demo") == 0) {
            opt->use_demo = true;
        } else if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            print_usage(stdout);
            exit(0);
        } else {
            fprintf(stderr, "vpad: unknown option \"%s\"\n", arg);
            return 0;
        }
    }
    return 1;
}

static int cmd_play(const play_options_t *opt) {
    vpad_scenario_t scenario;
    memset(&scenario, 0, sizeof(scenario));
    char err[512];
    err[0] = '\0';

    if (opt->use_demo) {
        if (!build_demo_scenario(&scenario)) {
            fprintf(stderr, "vpad: out of memory building demo\n");
            return 1;
        }
    } else if (!vpad_scenario_load(opt->scenario_path, &scenario, err, sizeof(err))) {
        fprintf(stderr, "vpad: %s\n", err[0] ? err : "failed to load scenario");
        return 1;
    }

    vpad_backend_t *backend = vpad_backend_open(opt->backend_spec, err, sizeof(err));
    if (!backend) {
        fprintf(stderr, "vpad: backend error: %s\n", err[0] ? err : "unknown error");
        vpad_scenario_free(&scenario);
        return 1;
    }

    run_stats_t totals;
    memset(&totals, 0, sizeof(totals));
    int rc = 0;
    double start = monotonic_seconds();
    for (size_t loop = 0; loop < opt->loops && rc == 0; ++loop) {
        rc = execute_scenario(&scenario, backend, opt->realtime, opt->speed, opt->quiet, &totals);
    }
    double elapsed = monotonic_seconds() - start;
    size_t event_count = scenario.count;
    vpad_backend_close(backend);
    vpad_scenario_free(&scenario);

    if (rc != 0) return rc;
    if (!opt->quiet) {
        fprintf(stderr, "vpad: played %zu event(s) x%zu, %zu update(s), %zu button edge(s) in %.3fs\n",
                event_count, opt->loops, totals.updates, totals.button_edges, elapsed);
    }
    return 0;
}

static int cmd_validate(const char *path) {
    if (!path) {
        fprintf(stderr, "vpad: validate needs --scenario FILE\n");
        return 1;
    }
    vpad_scenario_t scenario;
    char err[512];
    if (!vpad_scenario_load(path, &scenario, err, sizeof(err))) {
        fprintf(stderr, "vpad: invalid scenario: %s\n", err);
        return 1;
    }
    printf("OK: %s — %zu event(s)\n", path, scenario.count);
    vpad_scenario_free(&scenario);
    return 0;
}

static int cmd_backends(void) {
    size_t n = vpad_backend_count();
    for (size_t i = 0; i < n; ++i) {
        const vpad_backend_info_t *info = vpad_backend_info(i);
        printf("%-8s %-44s %s\n", info->name, info->summary, info->spec_example);
    }
    return 0;
}

static int cmd_doctor(void) {
    printf("vpad %s\n", VPAD_VERSION);
#if defined(__APPLE__)
    printf("platform: macOS\n");
#else
    printf("platform: non-macOS\n");
#endif
    printf("backends: %zu\n", vpad_backend_count());
    char err[512];
    err[0] = '\0';
    vpad_backend_t *b = vpad_backend_open("iohid", err, sizeof(err));
    if (b) {
        printf("iohid backend: available (device created)\n");
        vpad_backend_close(b);
    } else {
        printf("iohid backend: unavailable — %s\n", err[0] ? err : "unknown error");
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage(stderr);
        return 2;
    }
    const char *cmd = argv[1];

    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0) {
        print_usage(stdout);
        return 0;
    }
    if (strcmp(cmd, "version") == 0 || strcmp(cmd, "--version") == 0) {
        printf("vpad %s\n", VPAD_VERSION);
        return 0;
    }
    if (strcmp(cmd, "backends") == 0) return cmd_backends();
    if (strcmp(cmd, "doctor") == 0) return cmd_doctor();

    if (strcmp(cmd, "validate") == 0) {
        const char *path = NULL;
        for (int i = 2; i < argc; ++i) {
            if (strcmp(argv[i], "--scenario") == 0 && i + 1 < argc) {
                path = argv[++i];
            } else {
                fprintf(stderr, "vpad: unknown argument \"%s\"\n", argv[i]);
                return 2;
            }
        }
        return cmd_validate(path);
    }

    if (strcmp(cmd, "play") == 0) {
        play_options_t opt;
        if (!parse_play_options(argc, argv, 2, &opt)) return 2;
        if (!opt.use_demo && !opt.scenario_path) {
            fprintf(stderr, "vpad: play needs --scenario FILE (or use `vpad demo`)\n");
            return 2;
        }
        return cmd_play(&opt);
    }
    if (strcmp(cmd, "demo") == 0) {
        play_options_t opt;
        if (!parse_play_options(argc, argv, 2, &opt)) return 2;
        opt.use_demo = true;
        opt.scenario_path = NULL;
        return cmd_play(&opt);
    }

    fprintf(stderr, "vpad: unknown command \"%s\"\n\n", cmd);
    print_usage(stderr);
    return 2;
}
