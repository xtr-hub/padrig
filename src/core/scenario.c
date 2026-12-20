#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif
#endif

#include "padrig/scenario.h"

#include <ctype.h>
#include <errno.h>
#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "padrig_locale.h"
#include "padrig_file.h"
#include "padrig_str.h"

#define PADRIG_LINE_MAX 4096

static void set_error(char *err, size_t errcap, const char *fmt, ...) {
    if (!err || errcap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errcap, fmt, ap);
    va_end(ap);
}

static const char *skip_ws(const char *p) {
    while (*p && isspace((unsigned char)*p)) ++p;
    return p;
}

/* Finds a top-level flat JSON key. Scans member keys with the same quote/escape
 * state as validate_flat_object: only a string opening right after '{' or ','
 * at the top level is a key, so a decoy inside a string value (e.g.
 * "note":"\"button":"B") cannot shadow the real key the way a raw strstr would. */
static const char *find_key(const char *line, const char *key) {
    size_t keylen = strlen(key);
    const char *p = skip_ws(line);
    if (*p != '{') return NULL;
    ++p;
    int braces = 1, brackets = 0;
    bool in_str = false, esc = false, expect_key = true, is_key = false;
    const char *key_start = NULL;
    for (; *p; ++p) {
        char c = *p;
        if (in_str) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') {
                in_str = false;
                if (is_key) {
                    is_key = false;
                    if ((size_t)(p - key_start) == keylen &&
                        strncmp(key_start, key, keylen) == 0) {
                        const char *q = skip_ws(p + 1);
                        if (*q == ':') return skip_ws(q + 1);
                    }
                }
            }
            continue;
        }
        if (c == '"') {
            in_str = true;
            if (braces == 1 && brackets == 0 && expect_key) {
                is_key = true;
                key_start = p + 1;
                expect_key = false;
            }
            continue;
        }
        if (c == '{') ++braces;
        else if (c == '}') --braces;
        else if (c == '[') ++brackets;
        else if (c == ']') --brackets;
        else if (c == ',' && braces == 1 && brackets == 0) expect_key = true;
    }
    return NULL;
}

/* strtod is lax (hex 0x10, leading +, .5, 5., leading zeros 01); the scenario
 * format is JSON, so reject any token that is not a JSON number. p has no leading
 * whitespace (find_key skips it) and end is strtod's stop, so [p,end) is the token. */
static bool json_number_token(const char *p, const char *end) {
    if (p == end) return false;
    if (*p == '-') ++p;
    if (p == end) return false;
    if (*p == '0') {
        ++p;
        if (p != end && *p >= '0' && *p <= '9') return false; /* no leading zeros */
    } else if (*p >= '1' && *p <= '9') {
        while (p != end && *p >= '0' && *p <= '9') ++p;
    } else {
        return false;
    }
    if (p != end && *p == '.') {
        ++p;
        if (p == end || *p < '0' || *p > '9') return false;
        while (p != end && *p >= '0' && *p <= '9') ++p;
    }
    if (p != end && (*p == 'e' || *p == 'E')) {
        ++p;
        if (p != end && (*p == '+' || *p == '-')) ++p;
        if (p == end || *p < '0' || *p > '9') return false;
        while (p != end && *p >= '0' && *p <= '9') ++p;
    }
    return p == end;
}

/* Returns 1 for a finite number, 0 if the key is absent, -1 if invalid. */
static int get_number(const char *line, const char *key, double *out) {
    const char *p = find_key(line, key);
    if (!p) return 0;
    padrig_clocale_t loc;
    padrig_clocale_enter(&loc);
    errno = 0;
    char *end = NULL;
    double v = strtod(p, &end);
    padrig_clocale_leave(&loc);
    if (end == p || errno == ERANGE || !isfinite(v)) return -1;
    /* Reject subnormals uniformly: glibc/musl flag ERANGE for them but mingw does
     * not, so without this the same file validates differently per platform. */
    if (v != 0.0 && fabs(v) < DBL_MIN) return -1;
    if (!json_number_token(p, end)) return -1;
    if (*end && !isspace((unsigned char)*end) && *end != ',' && *end != '}') return -1;
    *out = v;
    return 1;
}

static bool get_string(const char *line, const char *key, char *out, size_t cap) {
    const char *p = find_key(line, key);
    if (!p || *p != '"' || cap == 0) return false;
    ++p;
    size_t n = 0;
    while (*p && *p != '"') {
        char c = *p++;
        if (c == '\\') {
            if (!*p) return false;
            char esc = *p++;
            switch (esc) {
                case '"': c = '"'; break;
                case '\\': c = '\\'; break;
                case '/': c = '/'; break;
                case 'n': c = '\n'; break;
                case 't': c = '\t'; break;
                case 'r': c = '\r'; break;
                default: return false;
            }
        }
        if (n + 1 >= cap) return false;
        out[n++] = c;
    }
    if (*p != '"') return false;
    out[n] = '\0';
    return true;
}

static bool get_bool(const char *line, const char *key, bool *out) {
    const char *p = find_key(line, key);
    if (!p) return false;
    const char *end = NULL;
    if (strncmp(p, "true", 4) == 0) {
        *out = true;
        end = p + 4;
    } else if (strncmp(p, "false", 5) == 0) {
        *out = false;
        end = p + 5;
    } else {
        return false;
    }
    return *end == '\0' || isspace((unsigned char)*end) || *end == ',' || *end == '}';
}

bool padrig_scenario_push(padrig_scenario_t *scenario, const padrig_event_t *event) {
    if (!scenario || !event) return false;
    if (scenario->count == scenario->capacity) {
        size_t next = scenario->capacity ? scenario->capacity * 2 : 16;
        padrig_event_t *grown = realloc(scenario->events, next * sizeof(*grown));
        if (!grown) return false;
        scenario->events = grown;
        scenario->capacity = next;
    }
    scenario->events[scenario->count++] = *event;
    return true;
}

void padrig_scenario_free(padrig_scenario_t *scenario) {
    if (!scenario) return;
    free(scenario->events);
    scenario->events = NULL;
    scenario->count = 0;
    scenario->capacity = 0;
}

/* Scenarios are one flat object per line. Reject nesting, leading/trailing
 * garbage, and unterminated objects so a stray nested key cannot shadow a real
 * one (e.g. {"extra":{"button":"B"},...,"button":"A"} pressing B). */
static bool validate_flat_object(const char *line, int lineno, char *err, size_t errcap) {
    const char *p = skip_ws(line);
    if (*p != '{') {
        set_error(err, errcap, "line %d: expected a single flat JSON object", lineno);
        return false;
    }
    int depth = 0;
    bool in_str = false, esc = false;
    const char *end = NULL;
    for (const char *q = p; *q; ++q) {
        char c = *q;
        if (in_str) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') { in_str = true; continue; }
        if (c == '{') {
            if (++depth > 1) {
                set_error(err, errcap, "line %d: nested objects are not allowed (scenarios are flat)",
                          lineno);
                return false;
            }
        } else if (c == '}') {
            if (--depth == 0) { end = q; break; }
        }
    }
    if (!end) {
        set_error(err, errcap, "line %d: unterminated JSON object", lineno);
        return false;
    }
    for (const char *q = end + 1; *q; ++q) {
        if (!isspace((unsigned char)*q)) {
            set_error(err, errcap, "line %d: unexpected content after the JSON object", lineno);
            return false;
        }
    }
    return true;
}

static bool parse_line(const char *line, int lineno, padrig_event_t *ev, char *err,
                       size_t errcap) {
    memset(ev, 0, sizeof(*ev));
    if (!validate_flat_object(line, lineno, err, errcap)) return false;
    char op[32];
    int t_rc = get_number(line, "t", &ev->time_s);
    if (t_rc != 1) {
        set_error(err, errcap, t_rc < 0 ? "line %d: \"t\" must be a finite number"
                                        : "line %d: missing numeric \"t\"", lineno);
        return false;
    }
    if (ev->time_s < 0.0) {
        set_error(err, errcap, "line %d: \"t\" must be >= 0", lineno);
        return false;
    }
    if (!get_string(line, "op", op, sizeof(op))) {
        set_error(err, errcap, "line %d: missing string \"op\"", lineno);
        return false;
    }

    double index_value = 0.0;
    int index_rc = get_number(line, "index", &index_value);
    if (index_rc < 0) {
        set_error(err, errcap, "line %d: \"index\" must be a finite number", lineno);
        return false;
    }
    if (index_rc > 0) {
        if (index_value < 0.0 || index_value > 3.0 ||
            index_value != (double)(int)index_value) {
            set_error(err, errcap, "line %d: \"index\" must be an integer in 0..3", lineno);
            return false;
        }
        ev->index = (int)index_value;
    }

    if (strcmp(op, "connect") == 0) {
        ev->type = PADRIG_EVENT_CONNECT;
    } else if (strcmp(op, "disconnect") == 0) {
        ev->type = PADRIG_EVENT_DISCONNECT;
    } else if (strcmp(op, "neutral") == 0) {
        ev->type = PADRIG_EVENT_NEUTRAL;
    } else if (strcmp(op, "press") == 0 || strcmp(op, "release") == 0 ||
               strcmp(op, "button") == 0) {
        char name[48];
        if (!get_string(line, "button", name, sizeof(name))) {
            char safe[64];
            padrig_escape(op, safe, sizeof(safe));
            set_error(err, errcap, "line %d: \"%s\" needs string \"button\"", lineno, safe);
            return false;
        }
        if (!padrig_button_from_name(name, &ev->button)) {
            char safe[96];
            padrig_escape(name, safe, sizeof(safe));
            set_error(err, errcap, "line %d: unknown button \"%s\"", lineno, safe);
            return false;
        }
        if (strcmp(op, "press") == 0) {
            ev->type = PADRIG_EVENT_PRESS;
            ev->pressed = true;
        } else if (strcmp(op, "release") == 0) {
            ev->type = PADRIG_EVENT_RELEASE;
            ev->pressed = false;
        } else {
            ev->type = PADRIG_EVENT_BUTTON;
            if (!get_bool(line, "pressed", &ev->pressed)) {
                set_error(err, errcap, "line %d: \"button\" needs boolean \"pressed\"", lineno);
                return false;
            }
        }
    } else if (strcmp(op, "trigger") == 0) {
        char axis[16];
        if (!get_string(line, "axis", axis, sizeof(axis))) {
            set_error(err, errcap, "line %d: \"trigger\" needs string \"axis\"", lineno);
            return false;
        }
        if (strcmp(axis, "LT") == 0 || strcmp(axis, "lt") == 0 || strcmp(axis, "left") == 0) {
            ev->right = false;
        } else if (strcmp(axis, "RT") == 0 || strcmp(axis, "rt") == 0 ||
                   strcmp(axis, "right") == 0) {
            ev->right = true;
        } else {
            char safe[64];
            padrig_escape(axis, safe, sizeof(safe));
            set_error(err, errcap, "line %d: unknown trigger axis \"%s\" (use LT or RT)", lineno,
                      safe);
            return false;
        }
        double value = 0.0;
        if (get_number(line, "value", &value) != 1 || value < 0.0 || value > 255.0) {
            set_error(err, errcap,
                      "line %d: trigger needs finite numeric \"value\" in 0..255", lineno);
            return false;
        }
        ev->type = PADRIG_EVENT_TRIGGER;
        /* Half away from zero from the exact fractional part (see gamepad.c). */
        long tv = (long)value;
        if (value - (double)tv >= 0.5) ++tv;
        ev->trigger = (uint8_t)tv;
    } else if (strcmp(op, "stick") == 0) {
        char stick[16];
        if (!get_string(line, "stick", stick, sizeof(stick))) {
            set_error(err, errcap, "line %d: \"stick\" needs string \"stick\"", lineno);
            return false;
        }
        if (strcmp(stick, "left") == 0 || strcmp(stick, "L") == 0) {
            ev->right = false;
        } else if (strcmp(stick, "right") == 0 || strcmp(stick, "R") == 0) {
            ev->right = true;
        } else {
            char safe[64];
            padrig_escape(stick, safe, sizeof(safe));
            set_error(err, errcap, "line %d: unknown stick \"%s\" (use left or right)", lineno,
                      safe);
            return false;
        }
        if (get_number(line, "x", &ev->x) != 1 || get_number(line, "y", &ev->y) != 1) {
            set_error(err, errcap, "line %d: stick needs finite numeric \"x\" and \"y\"", lineno);
            return false;
        }
        if (ev->x < -1.0 || ev->x > 1.0 || ev->y < -1.0 || ev->y > 1.0) {
            set_error(err, errcap, "line %d: stick x/y must be in -1.0..1.0", lineno);
            return false;
        }
        ev->type = PADRIG_EVENT_STICK;
    } else {
        char safe[128];
        padrig_escape(op, safe, sizeof(safe));
        set_error(err, errcap, "line %d: unknown op \"%s\"", lineno, safe);
        return false;
    }
    return true;
}

bool padrig_scenario_load(const char *path, padrig_scenario_t *out, char *err, size_t errcap) {
    if (!path || !out) {
        set_error(err, errcap, "invalid argument");
        return false;
    }
    memset(out, 0, sizeof(*out));
    /* Binary mode: Windows text mode collapses CRLF and treats 0x1A as EOF, which
     * silently drops events and diverges from POSIX. Read raw bytes and normalize
     * CRLF below so every platform counts the same content. */
    FILE *fp = padrig_fopen(path, "rb");
    if (!fp) {
        set_error(err, errcap, "cannot open %s: %s", path, strerror(errno));
        return false;
    }

    /* +4 leaves room for a UTF-8 BOM and a CRLF ending on top of the content cap,
     * so a BOM+CRLF file gets the same line budget as one without. With only +3
     * the final LF of a max-content BOM+CRLF line fell outside the read cap, the
     * CRLF normalize below could not fire, and the stray CR counted as content. */
    char line[PADRIG_LINE_MAX + 4];
    int lineno = 0;
    double last_time = -1.0;
    for (;;) {
        /* Read byte-by-byte so the length is exact: fgets+strlen stops at the
         * first NUL, which let pure-NUL files and a NUL at the buffer edge
         * smuggle content past the cap. fgetc counts every byte read. */
        size_t len = 0;
        int c = EOF;
        while (len + 1 < sizeof(line) && (c = fgetc(fp)) != EOF) {
            line[len++] = (char)c;
            if (c == '\n') break;
        }
        if (len == 0 && c == EOF) break;
        line[len] = '\0';
        ++lineno;
        /* A UTF-8 BOM (Windows Notepad/PowerShell emit one) is encoding, not content. */
        if (lineno == 1 && len >= 3 &&
            (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB &&
            (unsigned char)line[2] == 0xBF) {
            memmove(line, line + 3, len - 3);
            len -= 3;
            line[len] = '\0';
        }
        /* Normalize a trailing CRLF to LF so the content budget and parser see the
         * same bytes everywhere; binary mode keeps the \r that Windows text mode
         * would have dropped, and a CRLF ending is encoding, not content. */
        if (len >= 2 && line[len - 1] == '\n' && line[len - 2] == '\r') {
            line[len - 2] = '\n';
            --len;
            line[len] = '\0';
        }
        if (memchr(line, '\0', len) != NULL) {
            set_error(err, errcap, "line %d: embedded NUL byte", lineno);
            fclose(fp);
            padrig_scenario_free(out);
            return false;
        }
        /* Cap the content, not the raw bytes: the BOM stripped above is encoding
         * and must not shrink the budget. A buffer-full line with no newline has
         * content past the cap too, so over-length BOM lines report "line too
         * long" instead of being truncated into "unterminated JSON". */
        size_t content_len = (len > 0 && line[len - 1] == '\n') ? len - 1 : len;
        if (content_len > PADRIG_LINE_MAX - 2) {
            set_error(err, errcap, "line %d: line too long (max %zu bytes)",
                      lineno, (size_t)(PADRIG_LINE_MAX - 2));
            fclose(fp);
            padrig_scenario_free(out);
            return false;
        }
        char *p = line;
        while (*p && isspace((unsigned char)*p)) ++p;
        if (*p == '\0' || *p == '#') continue;

        padrig_event_t ev;
        if (!parse_line(p, lineno, &ev, err, errcap)) {
            fclose(fp);
            padrig_scenario_free(out);
            return false;
        }
        if (ev.time_s < last_time) {
            set_error(err, errcap, "line %d: timestamp %.6f goes backwards (previous %.6f)",
                      lineno, ev.time_s, last_time);
            fclose(fp);
            padrig_scenario_free(out);
            return false;
        }
        last_time = ev.time_s;
        if (!padrig_scenario_push(out, &ev)) {
            set_error(err, errcap, "line %d: out of memory", lineno);
            fclose(fp);
            padrig_scenario_free(out);
            return false;
        }
    }
    if (ferror(fp)) {
        set_error(err, errcap, "cannot read %s", path);
        fclose(fp);
        padrig_scenario_free(out);
        return false;
    }
    fclose(fp);
    return true;
}

void padrig_scenario_apply(const padrig_event_t *event, padrig_device_t *device, bool *emit_update) {
    bool emit = false;
    if (!event || !device) {
        if (emit_update) *emit_update = false;
        return;
    }

    switch (event->type) {
        case PADRIG_EVENT_CONNECT:
            device->index = (event->index < 0 || event->index > 3) ? 0 : event->index;
            padrig_device_connect(device, true);
            break;
        case PADRIG_EVENT_DISCONNECT:
            padrig_device_connect(device, false);
            break;
        case PADRIG_EVENT_PRESS:
            if (device->connected) padrig_device_set_button(device, event->button, true);
            emit = true;
            break;
        case PADRIG_EVENT_RELEASE:
            if (device->connected) padrig_device_set_button(device, event->button, false);
            emit = true;
            break;
        case PADRIG_EVENT_BUTTON:
            if (device->connected) padrig_device_set_button(device, event->button, event->pressed);
            emit = true;
            break;
        case PADRIG_EVENT_TRIGGER:
            if (device->connected) padrig_device_set_trigger(device, event->right, event->trigger);
            emit = true;
            break;
        case PADRIG_EVENT_STICK:
            if (device->connected) padrig_device_set_stick(device, event->right, event->x, event->y);
            emit = true;
            break;
        case PADRIG_EVENT_NEUTRAL:
            if (device->connected) padrig_device_neutral(device);
            emit = true;
            break;
    }
    if (emit_update) *emit_update = emit;
}

/* Shortest %g that still parses back to v, so relabeling an event (remap) never
 * nudges its timestamp or axis. A fixed %.9g drops digits past 9 significant. */
static int fmt_g(char *buf, size_t cap, double v) {
    if (v == 0.0) v = 0.0; /* fold -0.0 so the wire never carries "-0" */
    padrig_clocale_t loc;
    padrig_clocale_enter(&loc);
    int ret = -1;
    for (int prec = 1; prec <= 17; ++prec) {
        int n = snprintf(buf, cap, "%.*g", prec, v);
        if (n < 0 || (size_t)n >= cap) break;
        if (strtod(buf, NULL) == v) { ret = n; break; }
    }
    padrig_clocale_leave(&loc);
    return ret;
}

/* Nonzero subnormals are rejected by get_number; format must agree so anything
 * it emits re-parses (closes the library-API format->load round trip). */
static bool number_is_subnormal(double v) {
    return v != 0.0 && fabs(v) < DBL_MIN;
}

int padrig_event_format_json(const padrig_event_t *event, char *buf, size_t cap) {
    if (!event || !buf || cap == 0) return -1;
    buf[0] = '\0';
    if (!isfinite(event->time_s) || event->time_s < 0.0 ||
        number_is_subnormal(event->time_s)) return -1;
    if (event->index < 0 || event->index > 3) return -1;
    char t[32];
    if (fmt_g(t, sizeof(t), event->time_s) < 0) return -1;
    int n = -1;
    switch (event->type) {
        case PADRIG_EVENT_CONNECT:
            n = snprintf(buf, cap, "{\"t\":%s,\"op\":\"connect\",\"index\":%d}",
                         t, event->index);
            break;
        case PADRIG_EVENT_DISCONNECT:
            n = snprintf(buf, cap, "{\"t\":%s,\"op\":\"disconnect\",\"index\":%d}",
                         t, event->index);
            break;
        case PADRIG_EVENT_NEUTRAL:
            n = snprintf(buf, cap, "{\"t\":%s,\"op\":\"neutral\"}", t);
            break;
        case PADRIG_EVENT_PRESS:
        case PADRIG_EVENT_RELEASE:
            if ((int)event->button < 0 || (int)event->button >= (int)PADRIG_BUTTON_COUNT) return -1;
            n = snprintf(buf, cap, "{\"t\":%s,\"op\":\"%s\",\"button\":\"%s\"}",
                         t, event->type == PADRIG_EVENT_PRESS ? "press" : "release",
                         padrig_button_name(event->button));
            break;
        case PADRIG_EVENT_BUTTON:
            if ((int)event->button < 0 || (int)event->button >= (int)PADRIG_BUTTON_COUNT) return -1;
            n = snprintf(buf, cap, "{\"t\":%s,\"op\":\"button\",\"button\":\"%s\",\"pressed\":%s}",
                         t, padrig_button_name(event->button),
                         event->pressed ? "true" : "false");
            break;
        case PADRIG_EVENT_TRIGGER:
            n = snprintf(buf, cap, "{\"t\":%s,\"op\":\"trigger\",\"axis\":\"%s\",\"value\":%u}",
                         t, event->right ? "RT" : "LT", (unsigned)event->trigger);
            break;
        case PADRIG_EVENT_STICK: {
            if (!isfinite(event->x) || !isfinite(event->y) ||
                event->x < -1.0 || event->x > 1.0 || event->y < -1.0 || event->y > 1.0 ||
                number_is_subnormal(event->x) || number_is_subnormal(event->y)) {
                return -1;
            }
            char x[32], y[32];
            if (fmt_g(x, sizeof(x), event->x) < 0 || fmt_g(y, sizeof(y), event->y) < 0) return -1;
            n = snprintf(buf, cap, "{\"t\":%s,\"op\":\"stick\",\"stick\":\"%s\",\"x\":%s,\"y\":%s}",
                         t, event->right ? "right" : "left", x, y);
            break;
        }
    }
    if (n < 0 || (size_t)n >= cap) {
        buf[0] = '\0';
        return -1;
    }
    return n;
}
