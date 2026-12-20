#include "padrig/remap.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "padrig_str.h"

#define PADRIG_REMAP_NAME_MAX 48

static void set_error(char *err, size_t errcap, const char *fmt, ...) {
    if (!err || errcap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errcap, fmt, ap);
    va_end(ap);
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

typedef enum {
    PADRIG_REMAP_KIND_BUTTON = 0,
    PADRIG_REMAP_KIND_TRIGGER
} padrig_remap_kind_t;

static bool resolve_control(const char *name, padrig_remap_kind_t *kind, int *id) {
    if (streq_ci(name, "LT")) {
        *kind = PADRIG_REMAP_KIND_TRIGGER;
        *id = 0;
        return true;
    }
    if (streq_ci(name, "RT")) {
        *kind = PADRIG_REMAP_KIND_TRIGGER;
        *id = 1;
        return true;
    }
    padrig_button_t button;
    if (padrig_button_from_name(name, &button)) {
        *kind = PADRIG_REMAP_KIND_BUTTON;
        *id = (int)button;
        return true;
    }
    return false;
}

static void format_control(padrig_remap_kind_t kind, int id, char *buf, size_t cap) {
    if (kind == PADRIG_REMAP_KIND_TRIGGER) {
        snprintf(buf, cap, "%s", id ? "RT" : "LT");
    } else {
        snprintf(buf, cap, "%s", padrig_button_name((padrig_button_t)id));
    }
}

static const char *trim_left(const char *s, const char *end) {
    while (s < end && isspace((unsigned char)*s)) ++s;
    return s;
}

static const char *trim_right(const char *start, const char *end) {
    while (end > start && isspace((unsigned char)end[-1])) --end;
    return end;
}

static bool copy_name(const char *start, const char *end, char *out, size_t cap,
                      char *err, size_t errcap) {
    size_t len = (size_t)(end - start);
    if (len == 0) {
        set_error(err, errcap, "empty control name in mapping");
        return false;
    }
    if (len >= cap) {
        set_error(err, errcap, "control name is too long");
        return false;
    }
    memcpy(out, start, len);
    out[len] = '\0';
    return true;
}

void padrig_remap_init(padrig_remap_t *remap) {
    if (!remap) return;
    for (int i = 0; i < (int)PADRIG_BUTTON_COUNT; i++) remap->buttons[i] = (padrig_button_t)i;
    remap->trigger_right[0] = false;
    remap->trigger_right[1] = true;
}

bool padrig_remap_parse(padrig_remap_t *remap, const char *spec, char *err, size_t errcap) {
    if (!remap) {
        set_error(err, errcap, "invalid argument");
        return false;
    }
    padrig_remap_init(remap);
    if (!spec || !*spec) {
        set_error(err, errcap, "empty remap specification");
        return false;
    }

    padrig_remap_t tmp;
    padrig_remap_init(&tmp);
    bool seen_button[PADRIG_BUTTON_COUNT];
    bool seen_trigger[2] = {false, false};
    memset(seen_button, 0, sizeof(seen_button));
    bool any = false;

    const char *p = spec;
    while (*p) {
        const char *comma = strchr(p, ',');
        const char *seg_end = comma ? comma : p + strlen(p);
        const char *s = trim_left(p, seg_end);
        const char *e = trim_right(s, seg_end);
        if (s == e) {
            set_error(err, errcap, "empty mapping in remap specification");
            return false;
        }

        const char *eq = NULL;
        for (const char *q = s; q < e; ++q) {
            if (*q == '=') {
                if (eq) {
                    set_error(err, errcap, "multiple '=' in remap mapping");
                    return false;
                }
                eq = q;
            }
        }
        if (!eq) {
            set_error(err, errcap, "remap mapping needs SRC=DST");
            return false;
        }

        const char *ls = trim_left(s, eq);
        const char *le = trim_right(ls, eq);
        const char *rs = trim_left(eq + 1, e);
        const char *re = trim_right(rs, e);
        char src_name[PADRIG_REMAP_NAME_MAX];
        char dst_name[PADRIG_REMAP_NAME_MAX];
        if (!copy_name(ls, le, src_name, sizeof(src_name), err, errcap)) return false;
        if (!copy_name(rs, re, dst_name, sizeof(dst_name), err, errcap)) return false;

        padrig_remap_kind_t src_kind, dst_kind;
        int src_id = 0, dst_id = 0;
        if (!resolve_control(src_name, &src_kind, &src_id)) {
            char safe[PADRIG_REMAP_NAME_MAX * 4 + 1];
            padrig_escape(src_name, safe, sizeof(safe));
            set_error(err, errcap, "unknown source control \"%s\"", safe);
            return false;
        }
        if (!resolve_control(dst_name, &dst_kind, &dst_id)) {
            char safe[PADRIG_REMAP_NAME_MAX * 4 + 1];
            padrig_escape(dst_name, safe, sizeof(safe));
            set_error(err, errcap, "unknown destination control \"%s\"", safe);
            return false;
        }
        if (src_kind != dst_kind) {
            char sneed[PADRIG_REMAP_NAME_MAX];
            format_control(src_kind, src_id, sneed, sizeof(sneed));
            char dneed[PADRIG_REMAP_NAME_MAX];
            format_control(dst_kind, dst_id, dneed, sizeof(dneed));
            set_error(err, errcap, "cannot map %s to %s (buttons and triggers are mapped separately)",
                      sneed, dneed);
            return false;
        }

        if (src_kind == PADRIG_REMAP_KIND_BUTTON) {
            if (seen_button[src_id]) {
                set_error(err, errcap, "control %s is mapped more than once", padrig_button_name((padrig_button_t)src_id));
                return false;
            }
            seen_button[src_id] = true;
            tmp.buttons[src_id] = (padrig_button_t)dst_id;
        } else {
            if (seen_trigger[src_id]) {
                set_error(err, errcap, "control %s is mapped more than once", src_id ? "RT" : "LT");
                return false;
            }
            seen_trigger[src_id] = true;
            tmp.trigger_right[src_id] = dst_id != 0;
        }
        any = true;

        if (!comma) break;
        p = comma + 1;
        if (!*p) {
            set_error(err, errcap, "trailing comma in remap specification");
            return false;
        }
    }
    if (!any) {
        set_error(err, errcap, "empty remap specification");
        return false;
    }

    /* Every destination must be used exactly once across the full button set. */
    bool used_button[PADRIG_BUTTON_COUNT];
    memset(used_button, 0, sizeof(used_button));
    for (int i = 0; i < (int)PADRIG_BUTTON_COUNT; i++) {
        int dst = (int)tmp.buttons[i];
        if (dst < 0 || dst >= (int)PADRIG_BUTTON_COUNT) {
            set_error(err, errcap, "invalid destination for %s", padrig_button_name((padrig_button_t)i));
            return false;
        }
        if (used_button[dst]) {
            int other = 0;
            while (other < i && (int)tmp.buttons[other] != dst) ++other;
            set_error(err, errcap,
                      "button remap is not one-to-one: %s and %s both map to %s "
                      "(specify both directions for a swap)",
                      padrig_button_name((padrig_button_t)other),
                      padrig_button_name((padrig_button_t)i),
                      padrig_button_name((padrig_button_t)dst));
            return false;
        }
        used_button[dst] = true;
    }

    bool used_trigger[2] = {false, false};
    for (int i = 0; i < 2; i++) {
        int dst = tmp.trigger_right[i] ? 1 : 0;
        if (used_trigger[dst]) {
            int other = i == 0 ? 1 : 0;
            set_error(err, errcap,
                      "trigger remap is not one-to-one: %s and %s both map to %s "
                      "(specify both directions for a swap)",
                      other ? "RT" : "LT", i ? "RT" : "LT", dst ? "RT" : "LT");
            return false;
        }
        used_trigger[dst] = true;
    }

    *remap = tmp;
    return true;
}

bool padrig_remap_apply_event(const padrig_remap_t *remap, padrig_event_t *event) {
    if (!event) return false;
    switch (event->type) {
        case PADRIG_EVENT_PRESS:
        case PADRIG_EVENT_RELEASE:
        case PADRIG_EVENT_BUTTON:
            if ((int)event->button < 0 || (int)event->button >= (int)PADRIG_BUTTON_COUNT) return false;
            if (remap) event->button = remap->buttons[event->button];
            return true;
        case PADRIG_EVENT_TRIGGER:
            if (remap) event->right = remap->trigger_right[event->right ? 1 : 0];
            return true;
        case PADRIG_EVENT_CONNECT:
        case PADRIG_EVENT_DISCONNECT:
        case PADRIG_EVENT_STICK:
        case PADRIG_EVENT_NEUTRAL:
            return true;
        default:
            return false;
    }
}
