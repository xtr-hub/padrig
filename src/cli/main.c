/* main.c — vpad command-line interface (argument parsing, orchestration, timing). */
#define _POSIX_C_SOURCE 200809L
#include "vpad/backend.h"
#include "vpad/gamepad.h"
#include "vpad/remap.h"
#include "vpad/scenario.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>

#define VPAD_VERSION "0.1.0"

static void usage(FILE *out) {
    fprintf(out,
        "vpad %s — Virtual Gamepad Lab for macOS and Linux\n"
        "\n"
        "Usage:\n"
        "  vpad backends\n"
        "  vpad validate --scenario PATH [--remap SPEC | --remap-file PATH] [--quiet]\n"
        "  vpad remap --scenario PATH (--remap SPEC | --remap-file PATH) [--output PATH] [--quiet]\n"
        "  vpad play --scenario PATH [--backend SPEC] [--remap SPEC | --remap-file PATH] [--realtime] [--speed F] [--quiet]\n"
        "  vpad demo [--backend SPEC] [--remap SPEC | --remap-file PATH] [--realtime] [--speed F] [--quiet]\n"
        "  vpad doctor\n"
        "  vpad version\n"
        "\n"
        "Control remapping (--remap / --remap-file):\n"
        "  SPEC is comma-separated SRC=DST pairs forming a one-to-one permutation,\n"
        "  e.g. A=B,B=A,X=Y,Y=X,LT=RT,RT=LT. Buttons map to buttons and triggers\n"
        "  map only between LT and RT. Events are remapped before backend output.\n"
        "  --remap-file reads the same SRC=DST pairs from a UTF-8 file (one or more\n"
        "  per line; commas optional; blank lines and # comments ignored).\n"
        "  'vpad remap' writes the mapped scenario as canonical JSONL instead of playing it.\n"
        "\n"
        "Backend specs:\n"
        "  dump[:path]        human-readable trace (default stdout)\n"
        "  jsonl[:path]       wire JSON lines (default stdout)\n"
        "  udp:host:port      wire JSON datagrams over UDP\n"
        "  inject:/path       wire JSON lines to a UNIX stream socket\n"
        "  ojd[:profile]      macOS virtual gamepad via OpenJoystickDriver endpoint\n"
        "  iohid              experimental virtual HID gamepad (macOS, entitlement required)\n"
        "  null               discard events\n",
        VPAD_VERSION);
}

static void sleep_until(const struct timespec *start, double target_s) {
    if (target_s <= 0.0) return;
    int64_t start_ns = (int64_t)start->tv_sec * 1000000000LL + (int64_t)start->tv_nsec;
    int64_t target_ns = start_ns + (int64_t)(target_s * 1e9);
    for (;;) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        int64_t now_ns = (int64_t)now.tv_sec * 1000000000LL + (int64_t)now.tv_nsec;
        if (now_ns >= target_ns) break;
        int64_t diff = target_ns - now_ns;
        struct timespec req;
        req.tv_sec = (time_t)(diff / 1000000000LL);
        req.tv_nsec = (long)(diff % 1000000000LL);
        if (nanosleep(&req, NULL) != 0 && errno != EINTR) break;
    }
}

static const char *opt_value(int argc, char **argv, int *i, const char *name) {
    const char *arg = argv[*i];
    size_t n = strlen(name);
    if (strncmp(arg, name, n) == 0 && arg[n] == '=') return arg + n + 1;
    if (strcmp(arg, name) == 0) {
        if (*i + 1 >= argc) return NULL;
        ++(*i);
        return argv[*i];
    }
    return NULL;
}

static char *read_remap_file(const char *path, char *err, size_t errcap) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        snprintf(err, errcap, "cannot open %s: %s", path, strerror(errno));
        return NULL;
    }
    size_t cap = 256, len = 0;
    char *buf = malloc(cap);
    if (!buf) {
        fclose(fp);
        snprintf(err, errcap, "out of memory");
        return NULL;
    }
    buf[0] = '\0';

    char *line = NULL;
    size_t linecap = 0;
    int failed = 0;
    while (getline(&line, &linecap, fp) >= 0) {
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        char *s = line;
        while (*s && isspace((unsigned char)*s)) ++s;
        char *e = s + strlen(s);
        while (e > s && isspace((unsigned char)e[-1])) --e;
        if (e == s) continue;
        size_t n = (size_t)(e - s);
        if (len + n + 2 > cap) {
            while (len + n + 2 > cap) cap *= 2;
            char *grown = realloc(buf, cap);
            if (!grown) {
                failed = 1;
                break;
            }
            buf = grown;
        }
        if (len > 0) buf[len++] = ',';
        memcpy(buf + len, s, n);
        len += n;
        buf[len] = '\0';
    }
    if (ferror(fp)) failed = 1;
    free(line);
    fclose(fp);
    if (failed) {
        free(buf);
        snprintf(err, errcap, "cannot read %s", path);
        return NULL;
    }
    return buf;
}

static int load_remap_config(const char *spec, const char *file, vpad_remap_t *remap,
                             int *has_remap) {
    vpad_remap_init(remap);
    *has_remap = 0;
    if (!spec && !file) return 0;
    if (spec && file) {
        fprintf(stderr, "vpad: use either --remap SPEC or --remap-file PATH, not both\n");
        return 2;
    }
    char rerr[256];
    if (file) {
        char ferr[256];
        char *text = read_remap_file(file, ferr, sizeof(ferr));
        if (!text) {
            fprintf(stderr, "vpad: %s\n", ferr);
            return 2;
        }
        bool ok = vpad_remap_parse(remap, text, rerr, sizeof(rerr));
        free(text);
        if (!ok) {
            fprintf(stderr, "vpad: invalid --remap-file: %s\n", rerr);
            return 2;
        }
    } else {
        if (!vpad_remap_parse(remap, spec, rerr, sizeof(rerr))) {
            fprintf(stderr, "vpad: invalid --remap: %s\n", rerr);
            return 2;
        }
    }
    *has_remap = 1;
    return 0;
}

static int cmd_backends(void) {
    size_t n = vpad_backend_count();
    printf("Backends (%zu):\n", n);
    for (size_t i = 0; i < n; i++) {
        const vpad_backend_info_t *info = vpad_backend_info(i);
        if (!info) continue;
        printf("  %-8s %s\n", info->name, info->summary);
        printf("           example: --backend %s\n", info->spec_example);
    }
    return 0;
}

static int cmd_validate(int argc, char **argv) {
    const char *path = NULL;
    const char *remap_spec = NULL;
    const char *remap_file = NULL;
    int quiet = 0;
    for (int i = 0; i < argc; i++) {
        const char *v = opt_value(argc, argv, &i, "--scenario");
        if (v) { path = v; continue; }
        v = opt_value(argc, argv, &i, "--remap");
        if (v) { remap_spec = v; continue; }
        v = opt_value(argc, argv, &i, "--remap-file");
        if (v) { remap_file = v; continue; }
        if (strcmp(argv[i], "--quiet") == 0) { quiet = 1; continue; }
        fprintf(stderr, "vpad: validate: unknown argument \"%s\"\n", argv[i]);
        return 2;
    }
    if (!path) {
        fprintf(stderr, "vpad: validate requires --scenario PATH\n");
        return 2;
    }
    vpad_remap_t remap;
    int has_remap = 0;
    int rrc = load_remap_config(remap_spec, remap_file, &remap, &has_remap);
    if (rrc != 0) return rrc;
    vpad_scenario_t sc;
    char err[512];
    if (!vpad_scenario_load(path, &sc, err, sizeof(err))) {
        fprintf(stderr, "vpad: %s\n", err);
        return 1;
    }
    if (!quiet) printf("ok: %zu events in %s\n", sc.count, path);
    vpad_scenario_free(&sc);
    return 0;
}

static int play_loaded(const vpad_scenario_t *sc, const char *backend_spec,
                       const vpad_remap_t *remap,
                       int realtime, double speed, int quiet) {
    char err[512];
    vpad_backend_t *backend = vpad_backend_open(backend_spec, err, sizeof(err));
    if (!backend) {
        fprintf(stderr, "vpad: %s\n", err);
        return 1;
    }
    vpad_device_t dev;
    vpad_device_init(&dev, 0);
    struct timespec start;
    clock_gettime(CLOCK_MONOTONIC, &start);

    unsigned updates = 0, edges = 0;
    int rc = 0;
    for (size_t i = 0; i < sc->count; i++) {
        vpad_event_t mapped = sc->events[i];
        if (remap && !vpad_remap_apply_event(remap, &mapped)) {
            fprintf(stderr, "vpad: remap failed at t=%.3fs (event #%zu)\n",
                    mapped.time_s, i + 1);
            rc = 1;
            break;
        }
        const vpad_event_t *ev = &mapped;
        if (realtime) sleep_until(&start, ev->time_s / speed);
        bool emit_update = false;
        vpad_scenario_apply(ev, &dev, &emit_update);
        int brc = 0;
        switch (ev->type) {
            case VPAD_EVENT_CONNECT:
                brc = vpad_backend_connect(backend, ev->time_s, &dev);
                break;
            case VPAD_EVENT_DISCONNECT:
                brc = vpad_backend_disconnect(backend, ev->time_s, &dev);
                break;
            case VPAD_EVENT_PRESS:
            case VPAD_EVENT_RELEASE:
            case VPAD_EVENT_BUTTON:
            case VPAD_EVENT_TRIGGER:
            case VPAD_EVENT_STICK:
            case VPAD_EVENT_NEUTRAL:
                if (emit_update && dev.connected) {
                    brc = vpad_backend_update(backend, ev->time_s, &dev);
                    updates++;
                }
                if (ev->type == VPAD_EVENT_PRESS || ev->type == VPAD_EVENT_RELEASE ||
                    ev->type == VPAD_EVENT_BUTTON) {
                    edges++;
                }
                break;
        }
        if (brc != 0) {
            fprintf(stderr, "vpad: backend \"%s\" failed at t=%.3fs (event #%zu)\n",
                    backend_spec, ev->time_s, i + 1);
            rc = 1;
            break;
        }
    }
    vpad_backend_close(backend);
    if (!quiet) {
        fprintf(stderr, "vpad: played %zu events (%u updates, %u button edges) via %s\n",
                sc->count, updates, edges, backend_spec);
    }
    return rc;
}

static int cmd_play(int argc, char **argv) {
    const char *path = NULL;
    const char *backend_spec = "dump";
    const char *remap_spec = NULL;
    const char *remap_file = NULL;
    int realtime = 0, quiet = 0;
    double speed = 1.0;
    for (int i = 0; i < argc; i++) {
        const char *v = opt_value(argc, argv, &i, "--scenario");
        if (v) { path = v; continue; }
        v = opt_value(argc, argv, &i, "--backend");
        if (v) { backend_spec = v; continue; }
        v = opt_value(argc, argv, &i, "--remap");
        if (v) { remap_spec = v; continue; }
        v = opt_value(argc, argv, &i, "--remap-file");
        if (v) { remap_file = v; continue; }
        v = opt_value(argc, argv, &i, "--speed");
        if (v) {
            char *end = NULL;
            speed = strtod(v, &end);
            if (!end || end == v || *end || speed <= 0.0) {
                fprintf(stderr, "vpad: invalid --speed \"%s\" (must be > 0)\n", v);
                return 2;
            }
            continue;
        }
        if (strcmp(argv[i], "--realtime") == 0) { realtime = 1; continue; }
        if (strcmp(argv[i], "--quiet") == 0) { quiet = 1; continue; }
        fprintf(stderr, "vpad: play: unknown argument \"%s\"\n", argv[i]);
        return 2;
    }
    if (!path) {
        fprintf(stderr, "vpad: play requires --scenario PATH\n");
        return 2;
    }
    vpad_remap_t remap;
    int has_remap = 0;
    int rrc = load_remap_config(remap_spec, remap_file, &remap, &has_remap);
    if (rrc != 0) return rrc;
    vpad_scenario_t sc;
    char err[512];
    if (!vpad_scenario_load(path, &sc, err, sizeof(err))) {
        fprintf(stderr, "vpad: %s\n", err);
        return 1;
    }
    int rc = play_loaded(&sc, backend_spec, has_remap ? &remap : NULL,
                         realtime, speed, quiet);
    vpad_scenario_free(&sc);
    return rc;
}

static int push_event(vpad_scenario_t *sc, double t, vpad_event_type_t type, int index,
                      vpad_button_t button, bool pressed, bool right, uint8_t trigger,
                      double x, double y) {
    vpad_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.time_s = t;
    ev.type = type;
    ev.index = index;
    ev.button = button;
    ev.pressed = pressed;
    ev.right = right;
    ev.trigger = trigger;
    ev.x = x;
    ev.y = y;
    return vpad_scenario_push(sc, &ev) ? 0 : -1;
}

static int cmd_demo(int argc, char **argv) {
    const char *backend_spec = "dump";
    const char *remap_spec = NULL;
    const char *remap_file = NULL;
    int realtime = 0, quiet = 0;
    double speed = 1.0;
    for (int i = 0; i < argc; i++) {
        const char *v = opt_value(argc, argv, &i, "--backend");
        if (v) { backend_spec = v; continue; }
        v = opt_value(argc, argv, &i, "--remap");
        if (v) { remap_spec = v; continue; }
        v = opt_value(argc, argv, &i, "--remap-file");
        if (v) { remap_file = v; continue; }
        v = opt_value(argc, argv, &i, "--speed");
        if (v) {
            char *end = NULL;
            speed = strtod(v, &end);
            if (!end || end == v || *end || speed <= 0.0) {
                fprintf(stderr, "vpad: invalid --speed \"%s\" (must be > 0)\n", v);
                return 2;
            }
            continue;
        }
        if (strcmp(argv[i], "--realtime") == 0) { realtime = 1; continue; }
        if (strcmp(argv[i], "--quiet") == 0) { quiet = 1; continue; }
        fprintf(stderr, "vpad: demo: unknown argument \"%s\"\n", argv[i]);
        return 2;
    }
    vpad_remap_t remap;
    int has_remap = 0;
    int rrc = load_remap_config(remap_spec, remap_file, &remap, &has_remap);
    if (rrc != 0) return rrc;
    vpad_scenario_t sc;
    memset(&sc, 0, sizeof(sc));
    int ok = 0;
    ok |= push_event(&sc, 0.000, VPAD_EVENT_CONNECT, 0, VPAD_BUTTON_A, false, false, 0, 0, 0);
    ok |= push_event(&sc, 0.050, VPAD_EVENT_NEUTRAL, 0, VPAD_BUTTON_A, false, false, 0, 0, 0);
    ok |= push_event(&sc, 0.100, VPAD_EVENT_PRESS, 0, VPAD_BUTTON_A, true, false, 0, 0, 0);
    ok |= push_event(&sc, 0.250, VPAD_EVENT_RELEASE, 0, VPAD_BUTTON_A, false, false, 0, 0, 0);
    ok |= push_event(&sc, 0.300, VPAD_EVENT_TRIGGER, 0, VPAD_BUTTON_A, false, false, 128, 0, 0);
    ok |= push_event(&sc, 0.400, VPAD_EVENT_STICK, 0, VPAD_BUTTON_A, false, false, 0, 0.75, -0.25);
    ok |= push_event(&sc, 0.500, VPAD_EVENT_NEUTRAL, 0, VPAD_BUTTON_A, false, false, 0, 0, 0);
    ok |= push_event(&sc, 0.600, VPAD_EVENT_DISCONNECT, 0, VPAD_BUTTON_A, false, false, 0, 0, 0);
    if (ok != 0) {
        fprintf(stderr, "vpad: demo: out of memory\n");
        vpad_scenario_free(&sc);
        return 1;
    }
    int rc = play_loaded(&sc, backend_spec, has_remap ? &remap : NULL,
                         realtime, speed, quiet);
    vpad_scenario_free(&sc);
    return rc;
}

static int format_mapped_event(const vpad_remap_t *remap, const vpad_event_t *src,
                               char *buf, size_t cap) {
    vpad_event_t ev = *src;
    if (!vpad_remap_apply_event(remap, &ev)) return -1;
    return vpad_event_format_json(&ev, buf, cap);
}

static int cmd_remap(int argc, char **argv) {
    const char *path = NULL;
    const char *remap_spec = NULL;
    const char *remap_file = NULL;
    const char *output = NULL;
    int quiet = 0;
    for (int i = 0; i < argc; i++) {
        const char *v = opt_value(argc, argv, &i, "--scenario");
        if (v) { path = v; continue; }
        v = opt_value(argc, argv, &i, "--remap");
        if (v) { remap_spec = v; continue; }
        v = opt_value(argc, argv, &i, "--remap-file");
        if (v) { remap_file = v; continue; }
        v = opt_value(argc, argv, &i, "--output");
        if (v) { output = v; continue; }
        if (strcmp(argv[i], "--quiet") == 0) { quiet = 1; continue; }
        fprintf(stderr, "vpad: remap: unknown argument \"%s\"\n", argv[i]);
        return 2;
    }
    if (!path) {
        fprintf(stderr, "vpad: remap requires --scenario PATH\n");
        return 2;
    }
    if (!remap_spec && !remap_file) {
        fprintf(stderr, "vpad: remap requires --remap SPEC or --remap-file PATH\n");
        return 2;
    }
    vpad_remap_t remap;
    int has_remap = 0;
    int rrc = load_remap_config(remap_spec, remap_file, &remap, &has_remap);
    if (rrc != 0) return rrc;

    vpad_scenario_t sc;
    char err[512];
    if (!vpad_scenario_load(path, &sc, err, sizeof(err))) {
        fprintf(stderr, "vpad: %s\n", err);
        return 1;
    }

    /* Validate every mapped event before opening (or truncating) the output. */
    char line[512];
    for (size_t i = 0; i < sc.count; i++) {
        if (format_mapped_event(&remap, &sc.events[i], line, sizeof(line)) < 0) {
            fprintf(stderr, "vpad: remap: cannot format event #%zu\n", i + 1);
            vpad_scenario_free(&sc);
            return 1;
        }
    }

    int to_stdout = !output || strcmp(output, "-") == 0;
    const char *dest = to_stdout ? "stdout" : output;
    FILE *fp = stdout;
    if (!to_stdout) {
        fp = fopen(output, "w");
        if (!fp) {
            fprintf(stderr, "vpad: cannot open %s for writing: %s\n", output, strerror(errno));
            vpad_scenario_free(&sc);
            return 1;
        }
    }

    int rc = 0;
    size_t written = 0;
    for (size_t i = 0; i < sc.count; i++) {
        if (format_mapped_event(&remap, &sc.events[i], line, sizeof(line)) < 0 ||
            fprintf(fp, "%s\n", line) < 0) {
            fprintf(stderr, "vpad: remap: failed writing %s\n", dest);
            rc = 1;
            break;
        }
        written++;
    }
    if (rc == 0 && fflush(fp) != 0) {
        fprintf(stderr, "vpad: remap: failed writing %s\n", dest);
        rc = 1;
    }
    if (!to_stdout && fclose(fp) != 0 && rc == 0) {
        fprintf(stderr, "vpad: remap: failed closing %s\n", output);
        rc = 1;
    }
    if (rc == 0 && !quiet) {
        fprintf(stderr, "vpad: remapped %zu events -> %s\n", written, dest);
    }
    vpad_scenario_free(&sc);
    return rc;
}

static int file_exists(const char *path) {
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    fclose(fp);
    return 1;
}

static int cmd_doctor(void) {
    printf("vpad %s doctor\n", VPAD_VERSION);
    printf("  scenario format : JSONL, flat objects (docs/scenario-format.md)\n");
    printf("  wire protocol   : gpd_connect / gpd_update / gpd_disconnect\n");
    printf("  remapping       : --remap SPEC | --remap-file PATH; 'vpad remap' writes mapped JSONL\n");
    printf("  backends        : %zu registered\n", vpad_backend_count());
    for (size_t i = 0; i < vpad_backend_count(); i++) {
        const vpad_backend_info_t *info = vpad_backend_info(i);
        if (info) printf("    - %-8s %s\n", info->name, info->summary);
    }
    if (file_exists("examples/press_a.jsonl")) {
        vpad_scenario_t sc;
        char err[512];
        if (!vpad_scenario_load("examples/press_a.jsonl", &sc, err, sizeof(err))) {
            printf("  examples        : FAILED (%s)\n", err);
            return 1;
        }
        printf("  examples        : examples/press_a.jsonl ok (%zu events)\n", sc.count);
        vpad_scenario_free(&sc);
    } else {
        printf("  examples        : (run from repository root to validate examples/)\n");
    }
    printf("doctor: basic checks passed\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        usage(stderr);
        return 2;
    }
    const char *cmd = argv[1];
    if (strcmp(cmd, "backends") == 0) return cmd_backends();
    if (strcmp(cmd, "validate") == 0) return cmd_validate(argc - 2, argv + 2);
    if (strcmp(cmd, "remap") == 0) return cmd_remap(argc - 2, argv + 2);
    if (strcmp(cmd, "play") == 0) return cmd_play(argc - 2, argv + 2);
    if (strcmp(cmd, "demo") == 0) return cmd_demo(argc - 2, argv + 2);
    if (strcmp(cmd, "doctor") == 0) return cmd_doctor();
    if (strcmp(cmd, "version") == 0 || strcmp(cmd, "--version") == 0) {
        printf("vpad %s\n", VPAD_VERSION);
        return 0;
    }
    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0) {
        usage(stdout);
        return 0;
    }
    fprintf(stderr, "vpad: unknown command \"%s\" (run 'vpad --help')\n", cmd);
    return 2;
}
