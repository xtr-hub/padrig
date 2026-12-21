/* main.c: padrig command-line interface (argument parsing, orchestration, timing). */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "padrig/padrig.h"
#include "../backends/backend_ojd.h"
#include "../core/padrig_file.h"
#include "../core/padrig_str.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <io.h>
#include <fcntl.h>
#endif

typedef struct {
    int realtime;
    double speed;
    int quiet;
    unsigned repeat; /* total passes when loop is 0 */
    int loop;        /* repeat until SIGINT/SIGTERM */
} play_options_t;

static volatile sig_atomic_t g_stop_signal = 0;

static void on_stop_signal(int sig) {
#ifdef _WIN32
    /* The CRT resets the disposition to SIG_DFL around delivery; re-arm so a
     * second Ctrl-C during cleanup still exits 130 instead of hard-killing. */
    signal(sig, on_stop_signal);
#endif
    g_stop_signal = sig;
}

static void usage(FILE *out) {
    fprintf(out,
        "padrig %s: Virtual Gamepad Lab for macOS, Linux and Windows\n"
        "\n"
        "Usage:\n"
        "  padrig backends\n"
        "  padrig validate --scenario PATH [--remap SPEC | --remap-file PATH] [--quiet]\n"
        "  padrig remap --scenario PATH (--remap SPEC | --remap-file PATH) [--output PATH] [--quiet]\n"
        "  padrig expect --scenario PATH --expected PATH [--update]\n"
        "              [--remap SPEC | --remap-file PATH] [--quiet]\n"
        "  padrig play --scenario PATH [--backend SPEC] [--remap SPEC | --remap-file PATH]\n"
        "            [--realtime] [--speed F] [--repeat N | --loop] [--quiet]\n"
        "  padrig demo [--backend SPEC] [--remap SPEC | --remap-file PATH]\n"
        "            [--realtime] [--speed F] [--repeat N | --loop] [--quiet]\n"
        "  padrig doctor\n"
        "  padrig version\n"
        "\n"
        "Playback control:\n"
        "  --realtime paces events by scenario timestamps; --speed F scales that\n"
        "  clock and turns on realtime pacing. --repeat N replays the whole\n"
        "  scenario N times and --loop repeats it until SIGINT/SIGTERM (Ctrl-C),\n"
        "  then closes the backend cleanly. Later passes continue timestamps from\n"
        "  the previous pass and start from a neutral device. --loop requires a\n"
        "  scenario spanning at least a microsecond.\n"
        "\n"
        "Automated assertions (expect):\n"
        "  Compares the canonical jsonl backend output for a scenario against an\n"
        "  expected wire JSONL file, one line at a time. Exit 0 on match, 1 on a\n"
        "  mismatch or I/O error, and 2 on usage errors. --update rewrites the\n"
        "  expected file; the first mismatch is printed with expected and actual lines.\n"
        "\n"
        "Control remapping (--remap / --remap-file):\n"
        "  SPEC is comma-separated SRC=DST pairs forming a one-to-one permutation,\n"
        "  e.g. A=B,B=A,X=Y,Y=X,LT=RT,RT=LT. Buttons map to buttons and triggers\n"
        "  map only between LT and RT. Events are remapped before backend output.\n"
        "  --remap-file reads the same SRC=DST pairs from a UTF-8 file (one or more\n"
        "  per line; commas optional; blank lines and # comments ignored).\n"
        "  'padrig remap' writes the mapped scenario as canonical JSONL instead of playing it.\n"
        "\n"
        "Backend specs:\n"
        "  dump[:path]        human-readable trace (default stdout)\n"
        "  jsonl[:path]       wire JSON lines (default stdout)\n"
        "  udp:host:port      wire JSON datagrams over UDP\n"
        "  inject:/path       wire JSON lines to a UNIX stream socket\n"
        "  ojd[:profile]      virtual gamepad via OpenJoystickDriver endpoint (macOS/Linux)\n"
        "  vigem              virtual Xbox 360 pad via ViGEmBus (Windows)\n"
        "  iohid              experimental virtual HID gamepad (macOS, entitlement required)\n"
        "  null               discard events\n",
        PADRIG_VERSION);
}

static int64_t monotonic_ns(void) {
#ifdef _WIN32
    LARGE_INTEGER freq, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    int64_t sec = now.QuadPart / freq.QuadPart;
    int64_t rem = now.QuadPart % freq.QuadPart;
    return sec * 1000000000LL + rem * 1000000000LL / freq.QuadPart;
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    return (int64_t)now.tv_sec * 1000000000LL + (int64_t)now.tv_nsec;
#endif
}

/* Returns 0 on success, -1 when target_s is out of range. */
static int sleep_until(int64_t start_ns, double target_s) {
    if (g_stop_signal) return 0;
    if (target_s <= 0.0) return 0;
    if (!isfinite(target_s) || target_s > 9.0e9) return -1;
    double target_ns_d = (double)start_ns + target_s * 1e9;
    if (!isfinite(target_ns_d) || target_ns_d >= (double)INT64_MAX) return -1;
    int64_t target_ns = start_ns + (int64_t)(target_s * 1e9);
    for (;;) {
        if (g_stop_signal) break;
        int64_t now_ns = monotonic_ns();
        if (now_ns >= target_ns) break;
        int64_t diff = target_ns - now_ns;
#ifdef _WIN32
        /* Chunked Sleep keeps Ctrl-C responsive: the CRT raises the signal on
         * another thread, which does not interrupt Sleep. Clamp in 64-bit first
         * so a huge gap cannot wrap the DWORD cast. */
        int64_t ms = diff / 1000000LL;
        if (ms > 50) ms = 50;
        if (ms < 1) ms = 1;
        Sleep((DWORD)ms);
#else
        struct timespec req;
        req.tv_sec = (time_t)(diff / 1000000000LL);
        req.tv_nsec = (long)(diff % 1000000000LL);
        if (nanosleep(&req, NULL) != 0 && errno != EINTR) return -1;
#endif
    }
    return 0;
}

static const char *opt_value(int argc, char **argv, int *i, const char *name) {
    const char *arg = argv[*i];
    size_t n = strlen(name);
    if (strncmp(arg, name, n) == 0 && arg[n] == '=') {
        if (arg[n + 1] == '\0') {
            fprintf(stderr, "padrig: empty value for %s\n", name);
            exit(2);
        }
        return arg + n + 1;
    }
    if (strcmp(arg, name) == 0) {
        if (*i + 1 >= argc) {
            fprintf(stderr, "padrig: missing value for %s\n", name);
            exit(2);
        }
        ++(*i);
        if (argv[*i][0] == '\0') {
            fprintf(stderr, "padrig: empty value for %s\n", name);
            exit(2);
        }
        return argv[*i];
    }
    return NULL;
}

#ifdef _WIN32
/* MSVCRT has no getline; remap files are small, so fgetc is plenty. */
static long padrig_getline(char **line, size_t *cap, FILE *fp) {
    size_t len = 0;
    int c;
    while ((c = fgetc(fp)) != EOF) {
        if (len + 2 > *cap) {
            size_t ncap = *cap ? *cap * 2 : 128;
            char *grown = realloc(*line, ncap);
            if (!grown) { errno = ENOMEM; return -1; }
            *line = grown;
            *cap = ncap;
        }
        (*line)[len++] = (char)c;
        if (c == '\n') break;
    }
    if (len == 0) return -1;
    (*line)[len] = '\0';
    return (long)len;
}
#define getline padrig_getline
#endif

static char *read_remap_file(const char *path, char *err, size_t errcap) {
    /* Binary so a stray 0x1A is content the parser rejects, not a Windows text-mode
     * EOF that silently truncates the mapping (mirrors scenario.c). The isspace
     * trim below still strips a trailing CR, so CRLF files parse unchanged. */
    FILE *fp = padrig_fopen(path, "rb");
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
    const char *fail_msg = "cannot read";
    errno = 0;
    long nread;
    int lineno = 0;
    while ((nread = getline(&line, &linecap, fp)) >= 0) {
        ++lineno;
        if (memchr(line, '\0', (size_t)nread) != NULL) {
            failed = 1;
            fail_msg = "embedded NUL byte in";
            break;
        }
        /* A UTF-8 BOM (Windows Notepad/PowerShell) is encoding, not content; strip
         * it on line 1 so a BOM-prefixed remap file parses like a scenario does. */
        if (lineno == 1 && nread >= 3 &&
            (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB &&
            (unsigned char)line[2] == 0xBF) {
            memmove(line, line + 3, (size_t)nread - 3);
            nread -= 3;
            line[nread] = '\0';
        }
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
                fail_msg = "out of memory reading";
                break;
            }
            buf = grown;
        }
        if (len > 0) buf[len++] = ',';
        memcpy(buf + len, s, n);
        len += n;
        buf[len] = '\0';
    }
    if (errno == ENOMEM) {
        failed = 1;
        fail_msg = "out of memory reading";
    } else if (ferror(fp)) {
        failed = 1;
    }
    free(line);
    fclose(fp);
    if (failed) {
        free(buf);
        snprintf(err, errcap, "%s %s", fail_msg, path);
        return NULL;
    }
    return buf;
}

static int parse_positive_uint(const char *s, unsigned *out) {
    if (!s || !*s) return 0;
    for (const char *p = s; *p; ++p) {
        if (*p < '0' || *p > '9') return 0;
    }
    errno = 0;
    char *end = NULL;
    unsigned long value = strtoul(s, &end, 10);
    if (errno == ERANGE || !end || *end != '\0' || value == 0 || value > UINT_MAX) return 0;
    *out = (unsigned)value;
    return 1;
}

static int scenario_has_duration(const padrig_scenario_t *sc) {
    return sc && sc->count > 0 && sc->events[sc->count - 1].time_s > 0.0;
}

static int load_remap_config(const char *spec, const char *file, padrig_remap_t *remap,
                             int *has_remap) {
    padrig_remap_init(remap);
    *has_remap = 0;
    if (!spec && !file) return 0;
    if (spec && file) {
        fprintf(stderr, "padrig: use either --remap SPEC or --remap-file PATH, not both\n");
        return 2;
    }
    char rerr[256];
    if (file) {
        char ferr[256];
        char *text = read_remap_file(file, ferr, sizeof(ferr));
        if (!text) {
            fprintf(stderr, "padrig: %s\n", ferr);
            return 2;
        }
        bool ok = padrig_remap_parse(remap, text, rerr, sizeof(rerr));
        free(text);
        if (!ok) {
            fprintf(stderr, "padrig: invalid --remap-file: %s\n", rerr);
            return 2;
        }
    } else {
        if (!padrig_remap_parse(remap, spec, rerr, sizeof(rerr))) {
            fprintf(stderr, "padrig: invalid --remap: %s\n", rerr);
            return 2;
        }
    }
    *has_remap = 1;
    return 0;
}

static int cmd_backends(void) {
    size_t n = padrig_backend_count();
    printf("Backends (%zu):\n", n);
    for (size_t i = 0; i < n; i++) {
        const padrig_backend_info_t *info = padrig_backend_info(i);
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
        fprintf(stderr, "padrig: validate: unknown argument \"%s\"\n", argv[i]);
        return 2;
    }
    if (!path) {
        fprintf(stderr, "padrig: validate requires --scenario PATH\n");
        return 2;
    }
    padrig_remap_t remap;
    int has_remap = 0;
    int rrc = load_remap_config(remap_spec, remap_file, &remap, &has_remap);
    if (rrc != 0) return rrc;
    padrig_scenario_t sc;
    char err[512];
    if (!padrig_scenario_load(path, &sc, err, sizeof(err))) {
        fprintf(stderr, "padrig: %s\n", err);
        return 1;
    }
    if (!quiet) printf("ok: %zu events in %s\n", sc.count, path);
    padrig_scenario_free(&sc);
    return 0;
}

static int run_playback(padrig_backend_t *backend, const char *backend_spec,
                        const padrig_scenario_t *sc, const padrig_remap_t *remap,
                        const play_options_t *opts) {
    g_stop_signal = 0;
    void (*old_int)(int) = signal(SIGINT, on_stop_signal);
    void (*old_term)(int) = signal(SIGTERM, on_stop_signal);
    int saved_int = old_int != SIG_ERR;
    int saved_term = old_term != SIG_ERR;

    padrig_device_t dev;
    padrig_device_init(&dev, 0);
    int64_t start_ns = monotonic_ns();
#ifdef _WIN32
    if (opts->realtime) timeBeginPeriod(1);
#endif

    double duration = scenario_has_duration(sc) ? sc->events[sc->count - 1].time_s : 0.0;
    double base = 0.0;
    unsigned updates = 0, edges = 0, passes = 0;
    size_t processed = 0;
    size_t passes_left = opts->repeat;
    int rc = 0;
    for (;;) {
        if (passes > 0) {
            if (dev.connected) {
                int drc = padrig_backend_disconnect(backend, base, &dev);
                if (drc != 0) {
                    fprintf(stderr, "padrig: backend \"%s\" failed between passes\n",
                            backend_spec);
                    rc = 1;
                    break;
                }
            }
            padrig_device_init(&dev, 0);
        }
        if (g_stop_signal) break;
        for (size_t i = 0; i < sc->count; i++) {
            if (g_stop_signal) break;
            padrig_event_t mapped = sc->events[i];
            if (remap && !padrig_remap_apply_event(remap, &mapped)) {
                fprintf(stderr, "padrig: remap failed at t=%gs (event #%zu)\n",
                        base + mapped.time_s, i + 1);
                rc = 1;
                break;
            }
            mapped.time_s += base;
            if (!isfinite(mapped.time_s)) {
                fprintf(stderr, "padrig: timestamp overflow at event #%zu\n", i + 1);
                rc = 1;
                break;
            }
            const padrig_event_t *ev = &mapped;
            if (opts->realtime) {
                if (sleep_until(start_ns, ev->time_s / opts->speed) != 0) {
                    if (!g_stop_signal) {
                        fprintf(stderr,
                                "padrig: realtime delay is out of range at t=%gs (event #%zu)\n",
                                ev->time_s, i + 1);
                        rc = 1;
                    }
                    break;
                }
                if (g_stop_signal) break;
            }
            bool emit_update = false;
            padrig_scenario_apply(ev, &dev, &emit_update);
            int brc = 0;
            switch (ev->type) {
                case PADRIG_EVENT_CONNECT:
                    brc = padrig_backend_connect(backend, ev->time_s, &dev);
                    break;
                case PADRIG_EVENT_DISCONNECT:
                    brc = padrig_backend_disconnect(backend, ev->time_s, &dev);
                    break;
                case PADRIG_EVENT_PRESS:
                case PADRIG_EVENT_RELEASE:
                case PADRIG_EVENT_BUTTON:
                case PADRIG_EVENT_TRIGGER:
                case PADRIG_EVENT_STICK:
                case PADRIG_EVENT_NEUTRAL:
                    if (emit_update && dev.connected) {
                        brc = padrig_backend_update(backend, ev->time_s, &dev);
                        updates++;
                    }
                    if (ev->type == PADRIG_EVENT_PRESS || ev->type == PADRIG_EVENT_RELEASE ||
                        ev->type == PADRIG_EVENT_BUTTON) {
                        edges++;
                    }
                    break;
            }
            processed++;
            if (brc != 0) {
                fprintf(stderr, "padrig: backend \"%s\" failed at t=%gs (event #%zu)\n",
                        backend_spec, ev->time_s, i + 1);
                rc = 1;
                break;
            }
        }
        if (rc != 0 || g_stop_signal) break;
        passes++;
        if (!opts->loop) {
            if (--passes_left == 0) break;
        }
        base += duration;
        if (!isfinite(base)) {
            fprintf(stderr, "padrig: repeated timestamps overflow\n");
            rc = 1;
            break;
        }
    }

    padrig_backend_close(backend);
    int stop_sig = (int)g_stop_signal;
#ifdef _WIN32
    if (opts->realtime) timeEndPeriod(1);
#endif
    if (saved_int) signal(SIGINT, old_int);
    if (saved_term) signal(SIGTERM, old_term);

    if (!opts->quiet) {
        if (rc == 0 && stop_sig != 0) {
            fprintf(stderr,
                    "padrig: stopped after %u passes (%zu events, %u updates, %u button edges) via %s\n",
                    passes, processed, updates, edges, backend_spec);
        } else if (passes > 1) {
            fprintf(stderr,
                    "padrig: played %zu events in %u passes (%u updates, %u button edges) via %s\n",
                    processed, passes, updates, edges, backend_spec);
        } else {
            fprintf(stderr, "padrig: played %zu events (%u updates, %u button edges) via %s\n",
                    processed, updates, edges, backend_spec);
        }
    }
    if (rc != 0) return rc;
    return stop_sig ? 128 + stop_sig : 0;
}

/* An unrecognized backend name is a usage error (exit 2); a known name that
 * fails to open is a runtime/resource error (exit 1). */
static int backend_name_known(const char *spec) {
    if (!spec) return 0;
    const char *colon = strchr(spec, ':');
    size_t n = colon ? (size_t)(colon - spec) : strlen(spec);
    for (size_t i = 0; i < padrig_backend_count(); ++i) {
        const padrig_backend_info_t *info = padrig_backend_info(i);
        if (strlen(info->name) == n && strncmp(info->name, spec, n) == 0) return 1;
    }
    return 0;
}

static int play_loaded(const padrig_scenario_t *sc, const char *backend_spec,
                       const padrig_remap_t *remap, const play_options_t *opts) {
    char err[512];
    padrig_backend_t *backend = padrig_backend_open(backend_spec, err, sizeof(err));
    if (!backend) {
        fprintf(stderr, "padrig: %s\n", err);
        return backend_name_known(backend_spec) ? 1 : 2;
    }
    return run_playback(backend, backend_spec, sc, remap, opts);
}

static int cmd_play(int argc, char **argv) {
    const char *path = NULL;
    const char *backend_spec = "dump";
    const char *remap_spec = NULL;
    const char *remap_file = NULL;
    play_options_t opts = {0, 1.0, 0, 1, 0};
    int repeat_given = 0;
    int speed_given = 0;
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
            opts.speed = strtod(v, &end);
            if (!end || end == v || *end || !isfinite(opts.speed) || opts.speed <= 0.0) {
                fprintf(stderr, "padrig: invalid --speed \"%s\" (must be > 0 and finite)\n", v);
                return 2;
            }
            speed_given = 1;
            continue;
        }
        v = opt_value(argc, argv, &i, "--repeat");
        if (v) {
            if (!parse_positive_uint(v, &opts.repeat)) {
                fprintf(stderr, "padrig: invalid --repeat \"%s\" (must be an integer >= 1)\n", v);
                return 2;
            }
            repeat_given = 1;
            continue;
        }
        if (strcmp(argv[i], "--realtime") == 0) { opts.realtime = 1; continue; }
        if (strcmp(argv[i], "--loop") == 0) { opts.loop = 1; continue; }
        if (strcmp(argv[i], "--quiet") == 0) { opts.quiet = 1; continue; }
        fprintf(stderr, "padrig: play: unknown argument \"%s\"\n", argv[i]);
        return 2;
    }
    if (opts.loop && repeat_given) {
        fprintf(stderr, "padrig: use either --repeat N or --loop, not both\n");
        return 2;
    }
    if (speed_given) opts.realtime = 1;
    if (!path) {
        fprintf(stderr, "padrig: play requires --scenario PATH\n");
        return 2;
    }
    padrig_remap_t remap;
    int has_remap = 0;
    int rrc = load_remap_config(remap_spec, remap_file, &remap, &has_remap);
    if (rrc != 0) return rrc;
    padrig_scenario_t sc;
    char err[512];
    if (!padrig_scenario_load(path, &sc, err, sizeof(err))) {
        fprintf(stderr, "padrig: %s\n", err);
        return 1;
    }
    if (opts.loop) {
        double dur = scenario_has_duration(&sc) ? sc.events[sc.count - 1].time_s : 0.0;
        /* Below a microsecond the pacing target rounds to the start and the loop
         * busy-spins even with --realtime/--speed; require a meaningful span. */
        if (dur < 1e-6) {
            fprintf(stderr, "padrig: --loop requires a scenario spanning at least a microsecond\n");
            padrig_scenario_free(&sc);
            return 2;
        }
    }
    int rc = play_loaded(&sc, backend_spec, has_remap ? &remap : NULL, &opts);
    padrig_scenario_free(&sc);
    return rc;
}

static int push_event(padrig_scenario_t *sc, double t, padrig_event_type_t type, int index,
                      padrig_button_t button, bool pressed, bool right, uint8_t trigger,
                      double x, double y) {
    padrig_event_t ev;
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
    return padrig_scenario_push(sc, &ev) ? 0 : -1;
}

static int cmd_demo(int argc, char **argv) {
    const char *backend_spec = "dump";
    const char *remap_spec = NULL;
    const char *remap_file = NULL;
    play_options_t opts = {0, 1.0, 0, 1, 0};
    int repeat_given = 0;
    int speed_given = 0;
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
            opts.speed = strtod(v, &end);
            if (!end || end == v || *end || !isfinite(opts.speed) || opts.speed <= 0.0) {
                fprintf(stderr, "padrig: invalid --speed \"%s\" (must be > 0 and finite)\n", v);
                return 2;
            }
            speed_given = 1;
            continue;
        }
        v = opt_value(argc, argv, &i, "--repeat");
        if (v) {
            if (!parse_positive_uint(v, &opts.repeat)) {
                fprintf(stderr, "padrig: invalid --repeat \"%s\" (must be an integer >= 1)\n", v);
                return 2;
            }
            repeat_given = 1;
            continue;
        }
        if (strcmp(argv[i], "--realtime") == 0) { opts.realtime = 1; continue; }
        if (strcmp(argv[i], "--loop") == 0) { opts.loop = 1; continue; }
        if (strcmp(argv[i], "--quiet") == 0) { opts.quiet = 1; continue; }
        fprintf(stderr, "padrig: demo: unknown argument \"%s\"\n", argv[i]);
        return 2;
    }
    if (opts.loop && repeat_given) {
        fprintf(stderr, "padrig: use either --repeat N or --loop, not both\n");
        return 2;
    }
    if (speed_given) opts.realtime = 1;
    padrig_remap_t remap;
    int has_remap = 0;
    int rrc = load_remap_config(remap_spec, remap_file, &remap, &has_remap);
    if (rrc != 0) return rrc;
    padrig_scenario_t sc;
    memset(&sc, 0, sizeof(sc));
    int ok = 0;
    ok |= push_event(&sc, 0.000, PADRIG_EVENT_CONNECT, 0, PADRIG_BUTTON_A, false, false, 0, 0, 0);
    ok |= push_event(&sc, 0.050, PADRIG_EVENT_NEUTRAL, 0, PADRIG_BUTTON_A, false, false, 0, 0, 0);
    ok |= push_event(&sc, 0.100, PADRIG_EVENT_PRESS, 0, PADRIG_BUTTON_A, true, false, 0, 0, 0);
    ok |= push_event(&sc, 0.250, PADRIG_EVENT_RELEASE, 0, PADRIG_BUTTON_A, false, false, 0, 0, 0);
    ok |= push_event(&sc, 0.300, PADRIG_EVENT_TRIGGER, 0, PADRIG_BUTTON_A, false, false, 128, 0, 0);
    ok |= push_event(&sc, 0.400, PADRIG_EVENT_STICK, 0, PADRIG_BUTTON_A, false, false, 0, 0.75, -0.25);
    ok |= push_event(&sc, 0.500, PADRIG_EVENT_NEUTRAL, 0, PADRIG_BUTTON_A, false, false, 0, 0, 0);
    ok |= push_event(&sc, 0.600, PADRIG_EVENT_DISCONNECT, 0, PADRIG_BUTTON_A, false, false, 0, 0, 0);
    if (ok != 0) {
        fprintf(stderr, "padrig: demo: out of memory\n");
        padrig_scenario_free(&sc);
        return 1;
    }
    int rc = play_loaded(&sc, backend_spec, has_remap ? &remap : NULL, &opts);
    padrig_scenario_free(&sc);
    return rc;
}

static int format_mapped_event(const padrig_remap_t *remap, const padrig_event_t *src,
                               char *buf, size_t cap) {
    padrig_event_t ev = *src;
    if (!padrig_remap_apply_event(remap, &ev)) return -1;
    return padrig_event_format_json(&ev, buf, cap);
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
        fprintf(stderr, "padrig: remap: unknown argument \"%s\"\n", argv[i]);
        return 2;
    }
    if (!path) {
        fprintf(stderr, "padrig: remap requires --scenario PATH\n");
        return 2;
    }
    if (!remap_spec && !remap_file) {
        fprintf(stderr, "padrig: remap requires --remap SPEC or --remap-file PATH\n");
        return 2;
    }
    padrig_remap_t remap;
    int has_remap = 0;
    int rrc = load_remap_config(remap_spec, remap_file, &remap, &has_remap);
    if (rrc != 0) return rrc;

    padrig_scenario_t sc;
    char err[512];
    if (!padrig_scenario_load(path, &sc, err, sizeof(err))) {
        fprintf(stderr, "padrig: %s\n", err);
        return 1;
    }

    /* Validate every mapped event before opening (or truncating) the output. */
    char line[512];
    for (size_t i = 0; i < sc.count; i++) {
        if (format_mapped_event(&remap, &sc.events[i], line, sizeof(line)) < 0) {
            fprintf(stderr, "padrig: remap: cannot format event #%zu\n", i + 1);
            padrig_scenario_free(&sc);
            return 1;
        }
    }

    int to_stdout = !output || strcmp(output, "-") == 0;
    const char *dest = to_stdout ? "stdout" : output;
    FILE *fp = stdout;
    if (!to_stdout) {
        fp = padrig_fopen(output, "wb");
        if (!fp) {
            fprintf(stderr, "padrig: cannot open %s for writing: %s\n", output, strerror(errno));
            padrig_scenario_free(&sc);
            return 1;
        }
    }

    int rc = 0;
    size_t written = 0;
    for (size_t i = 0; i < sc.count; i++) {
        if (format_mapped_event(&remap, &sc.events[i], line, sizeof(line)) < 0 ||
            fprintf(fp, "%s\n", line) < 0) {
            fprintf(stderr, "padrig: remap: failed writing %s\n", dest);
            rc = 1;
            break;
        }
        written++;
    }
    if (rc == 0 && fflush(fp) != 0) {
        fprintf(stderr, "padrig: remap: failed writing %s\n", dest);
        rc = 1;
    }
    if (!to_stdout && fclose(fp) != 0 && rc == 0) {
        fprintf(stderr, "padrig: remap: failed closing %s\n", output);
        rc = 1;
    }
    if (rc == 0 && !quiet) {
        fprintf(stderr, "padrig: remapped %zu events -> %s\n", written, dest);
    }
    padrig_scenario_free(&sc);
    return rc;
}

static char *read_entire_file(const char *path, size_t *out_len, char *err, size_t errcap) {
    FILE *fp = padrig_fopen(path, "rb");
    if (!fp) {
        snprintf(err, errcap, "cannot open %s: %s", path, strerror(errno));
        return NULL;
    }
    size_t cap = 4096, len = 0;
    char *buf = malloc(cap);
    if (!buf) {
        fclose(fp);
        snprintf(err, errcap, "out of memory");
        return NULL;
    }
    for (;;) {
        if (cap - len < 2) {
            size_t ncap = cap * 2;
            char *grown = realloc(buf, ncap);
            if (!grown) {
                free(buf);
                fclose(fp);
                snprintf(err, errcap, "out of memory");
                return NULL;
            }
            buf = grown;
            cap = ncap;
        }
        size_t want = cap - len - 1;
        size_t got = fread(buf + len, 1, want, fp);
        len += got;
        if (got < want) {
            if (ferror(fp)) {
                free(buf);
                fclose(fp);
                snprintf(err, errcap, "cannot read %s", path);
                return NULL;
            }
            break;
        }
    }
    fclose(fp);
    buf[len] = '\0';
    *out_len = len;
    return buf;
}

typedef struct {
    const char *data;
    size_t len;
    size_t off;
} line_iter_t;

static bool next_line(line_iter_t *it, const char **line, size_t *line_len, bool strip_cr) {
    if (it->off >= it->len) return false;
    size_t start = it->off;
    const char *nl = memchr(it->data + start, '\n', it->len - start);
    size_t end = nl ? (size_t)(nl - it->data) : it->len;
    it->off = nl ? end + 1 : it->len;
    if (strip_cr && end > start && it->data[end - 1] == '\r') --end;
    *line = it->data + start;
    *line_len = end - start;
    return true;
}

static void print_snapshot_line(FILE *out, const char *label, const char *line,
                                size_t len, bool present) {
    if (!present) {
        fprintf(out, "  %-8s <missing>\n", label);
        return;
    }
    const size_t max = 240;
    fprintf(out, "  %-8s ", label);
    size_t show = len < max ? len : max;
    if (line && show > 0) {
        char safe[240 * 4 + 1];
        padrig_escape_n(line, show, safe, sizeof(safe));
        fputs(safe, out);
    }
    if (len > show) fprintf(out, "... (%zu bytes total)", len);
    fputc('\n', out);
}

static bool compare_wire_jsonl(const char *expected, size_t expected_len,
                               const char *actual, size_t actual_len,
                               const char *expected_path) {
    line_iter_t exp = {expected, expected_len, 0};
    line_iter_t act = {actual, actual_len, 0};
    size_t line_no = 0;
    for (;;) {
        const char *el = NULL;
        const char *al = NULL;
        size_t el_len = 0, al_len = 0;
        bool has_e = next_line(&exp, &el, &el_len, true);
        bool has_a = next_line(&act, &al, &al_len, false);
        if (!has_e && !has_a) return true;
        line_no++;
        if (has_e && has_a && el_len == al_len &&
            (el_len == 0 || memcmp(el, al, el_len) == 0)) {
            continue;
        }
        fprintf(stderr, "padrig: expect: mismatch at line %zu\n", line_no);
        print_snapshot_line(stderr, "expected", el, el_len, has_e);
        print_snapshot_line(stderr, "actual", al, al_len, has_a);
        fprintf(stderr, "padrig: expect: %s differs (run with --update to rewrite it)\n",
                expected_path);
        return false;
    }
}

static size_t count_wire_lines(const char *buf, size_t len) {
    size_t n = 0;
    for (size_t i = 0; i < len; i++) {
        if (buf[i] == '\n') n++;
    }
    return n;
}

static int cmd_expect(int argc, char **argv) {
    const char *path = NULL;
    const char *expected_path = NULL;
    const char *remap_spec = NULL;
    const char *remap_file = NULL;
    int update = 0, quiet = 0;
    for (int i = 0; i < argc; i++) {
        const char *v = opt_value(argc, argv, &i, "--scenario");
        if (v) { path = v; continue; }
        v = opt_value(argc, argv, &i, "--expected");
        if (v) { expected_path = v; continue; }
        v = opt_value(argc, argv, &i, "--remap");
        if (v) { remap_spec = v; continue; }
        v = opt_value(argc, argv, &i, "--remap-file");
        if (v) { remap_file = v; continue; }
        if (strcmp(argv[i], "--update") == 0) { update = 1; continue; }
        if (strcmp(argv[i], "--quiet") == 0) { quiet = 1; continue; }
        fprintf(stderr, "padrig: expect: unknown argument \"%s\"\n", argv[i]);
        return 2;
    }
    if (!path) {
        fprintf(stderr, "padrig: expect requires --scenario PATH\n");
        return 2;
    }
    if (!expected_path) {
        fprintf(stderr, "padrig: expect requires --expected PATH\n");
        return 2;
    }
    padrig_remap_t remap;
    int has_remap = 0;
    int rrc = load_remap_config(remap_spec, remap_file, &remap, &has_remap);
    if (rrc != 0) return rrc;
    padrig_scenario_t sc;
    char err[512];
    if (!padrig_scenario_load(path, &sc, err, sizeof(err))) {
        fprintf(stderr, "padrig: %s\n", err);
        return 1;
    }

    /* Capture through the real jsonl backend so snapshots match its output. */
    char *actual = NULL;
    size_t actual_len = 0;
    padrig_backend_t *capture = padrig_backend_jsonl_capture_open(
        &actual, &actual_len, err, sizeof(err));
    if (!capture) {
        fprintf(stderr, "padrig: %s\n", err);
        padrig_scenario_free(&sc);
        return 1;
    }
    play_options_t opts = {0, 1.0, 1, 1, 0};
    int rc = run_playback(capture, "jsonl", &sc, has_remap ? &remap : NULL, &opts);
    padrig_scenario_free(&sc);
    if (rc != 0) {
        free(actual);
        return rc;
    }

    if (update) {
        FILE *fp = padrig_fopen(expected_path, "wb");
        if (!fp) {
            fprintf(stderr, "padrig: cannot open %s for writing: %s\n", expected_path,
                    strerror(errno));
            rc = 1;
        } else {
            size_t wrote = actual_len > 0 ? fwrite(actual, 1, actual_len, fp) : 0;
            int close_rc = fclose(fp);
            if (wrote != actual_len || close_rc != 0) {
                fprintf(stderr, "padrig: failed writing %s\n", expected_path);
                rc = 1;
            } else if (!quiet) {
                printf("updated: %zu wire lines -> %s\n",
                       count_wire_lines(actual, actual_len), expected_path);
            }
        }
    } else {
        size_t expected_len = 0;
        char ferr[256];
        char *expected = read_entire_file(expected_path, &expected_len, ferr, sizeof(ferr));
        if (!expected) {
            fprintf(stderr, "padrig: %s\n", ferr);
            rc = 1;
        } else {
            if (compare_wire_jsonl(expected, expected_len, actual, actual_len, expected_path)) {
                if (!quiet) {
                    printf("ok: %zu wire lines match %s\n",
                           count_wire_lines(actual, actual_len), expected_path);
                }
            } else {
                rc = 1;
            }
            free(expected);
        }
    }
    free(actual);
    return rc;
}

static int file_exists(const char *path) {
    FILE *fp = padrig_fopen(path, "r");
    if (!fp) return 0;
    fclose(fp);
    return 1;
}

static int cmd_doctor(void) {
    printf("padrig %s doctor\n", PADRIG_VERSION);
    printf("  scenario format : JSONL, flat objects (docs/scenario-format.md)\n");
    printf("  wire protocol   : gpd_connect / gpd_update / gpd_disconnect\n");
    printf("  remapping       : --remap SPEC | --remap-file PATH; 'padrig remap' writes mapped JSONL\n");
    printf("  assertions      : 'padrig expect --scenario PATH --expected WIRE.jsonl [--update]'\n");
    printf("  backends        : %zu registered\n", padrig_backend_count());
    for (size_t i = 0; i < padrig_backend_count(); i++) {
        const padrig_backend_info_t *info = padrig_backend_info(i);
        if (info) printf("    - %-8s %s\n", info->name, info->summary);
    }
    if (file_exists("examples/press_a.jsonl")) {
        padrig_scenario_t sc;
        char err[512];
        if (!padrig_scenario_load("examples/press_a.jsonl", &sc, err, sizeof(err))) {
            printf("  examples        : FAILED (%s)\n", err);
            return 1;
        }
        printf("  examples        : examples/press_a.jsonl ok (%zu events)\n", sc.count);
        padrig_scenario_free(&sc);
    } else {
        printf("  examples        : (run from repository root to validate examples/)\n");
    }
    char ojd_detail[512];
    (void)padrig_ojd_probe(ojd_detail, sizeof(ojd_detail));
    printf("  ojd endpoint    : %s\n", ojd_detail);
    const char *ojd_token = getenv("PADRIG_OJD_TOKEN");
    const char *ojd_token_file = getenv("PADRIG_OJD_TOKEN_FILE");
    if (ojd_token && *ojd_token) {
        printf("  ojd token       : PADRIG_OJD_TOKEN is set\n");
    } else if (ojd_token_file && *ojd_token_file) {
        printf("  ojd token       : PADRIG_OJD_TOKEN_FILE=%s\n", ojd_token_file);
    } else {
        printf("  ojd token       : not configured (docs/backends.md)\n");
    }
#ifdef _WIN32
    char vigem_detail[512];
    if (padrig_vigem_probe(vigem_detail, sizeof(vigem_detail)) == 0)
        printf("  vigem bus       : %s\n", vigem_detail);
    else
        printf("  vigem bus       : NOT READY - %s\n", vigem_detail);
#else
    printf("  vigem bus       : only available on Windows (ViGEmBus)\n");
#endif
    printf("doctor: basic checks passed\n");
    return 0;
}

/* Info commands take no arguments; a stray flag is a usage error, not silence. */
static int info_extra_args(int argc, char **argv, const char *cmd) {
    if (argc > 2) {
        fprintf(stderr, "padrig: %s: unknown argument \"%s\"\n", cmd, argv[2]);
        return 2;
    }
    return 0;
}

static int padrig_main(int argc, char **argv);

#ifdef _WIN32
/* Convert the wide argv to UTF-8 so non-ASCII paths and backend specs survive;
 * the body works in UTF-8 on every platform. Linked with -municode (Makefile). */
static char *wide_to_utf8(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    char *s = malloc((size_t)n);
    if (s) WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}
int wmain(int argc, wchar_t **wargv) {
    char **argv = calloc((size_t)argc + 1, sizeof(*argv));
    if (!argv) return 1;
    int rc = 1, i;
    for (i = 0; i < argc; ++i) {
        argv[i] = wide_to_utf8(wargv[i]);
        if (!argv[i]) goto done;
    }
    rc = padrig_main(argc, argv);
done:
    for (int j = 0; j < i; ++j) free(argv[j]);
    free(argv);
    return rc;
}
#else
int main(int argc, char **argv) { return padrig_main(argc, argv); }
#endif

static int padrig_main(int argc, char **argv) {
#ifdef _WIN32
    /* MSVCRT text mode would turn wire \n into \r\n; keep output byte-exact. */
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
    if (argc < 2) {
        usage(stderr);
        return 2;
    }
    const char *cmd = argv[1];
    if (strcmp(cmd, "backends") == 0) {
        int rc = info_extra_args(argc, argv, cmd);
        return rc ? rc : cmd_backends();
    }
    if (strcmp(cmd, "validate") == 0) return cmd_validate(argc - 2, argv + 2);
    if (strcmp(cmd, "remap") == 0) return cmd_remap(argc - 2, argv + 2);
    if (strcmp(cmd, "expect") == 0) return cmd_expect(argc - 2, argv + 2);
    if (strcmp(cmd, "play") == 0) return cmd_play(argc - 2, argv + 2);
    if (strcmp(cmd, "demo") == 0) return cmd_demo(argc - 2, argv + 2);
    if (strcmp(cmd, "doctor") == 0) {
        int rc = info_extra_args(argc, argv, cmd);
        return rc ? rc : cmd_doctor();
    }
    if (strcmp(cmd, "version") == 0 || strcmp(cmd, "--version") == 0) {
        int rc = info_extra_args(argc, argv, cmd);
        if (rc) return rc;
        printf("padrig %s\n", PADRIG_VERSION);
        return 0;
    }
    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0) {
        int rc = info_extra_args(argc, argv, cmd);
        if (rc) return rc;
        usage(stdout);
        return 0;
    }
    fprintf(stderr, "padrig: unknown command \"%s\" (run 'padrig --help')\n", cmd);
    return 2;
}
