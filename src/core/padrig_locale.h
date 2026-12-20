/* padrig_locale.h: locale-independent float conversions for the wire formats.
 * The wire uses '.' decimals; an embedder that calls setlocale(LC_ALL, "") must
 * not turn them into ','. These guards switch only the calling thread's numeric
 * locale to "C" and restore it afterwards, never touching the global locale. */
#ifndef PADRIG_LOCALE_H
#define PADRIG_LOCALE_H

#ifdef _WIN32

#include <locale.h>
#include <stdio.h>

typedef struct {
    int mode;
    char saved[256];
} padrig_clocale_t;

static inline void padrig_clocale_enter(padrig_clocale_t *g) {
    g->mode = _configthreadlocale(_ENABLE_PER_THREAD_LOCALE);
    const char *cur = setlocale(LC_NUMERIC, NULL);
    /* setlocale reuses its return buffer, so copy before the next call. */
    snprintf(g->saved, sizeof(g->saved), "%s", cur ? cur : "C");
    setlocale(LC_NUMERIC, "C");
}

static inline void padrig_clocale_leave(padrig_clocale_t *g) {
    setlocale(LC_NUMERIC, g->saved);
    _configthreadlocale(g->mode);
}

#else

#include <locale.h>
#include <pthread.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif

typedef struct {
    locale_t old;
} padrig_clocale_t;

static locale_t padrig_c_locale;
static pthread_once_t padrig_c_once = PTHREAD_ONCE_INIT;

static inline void padrig_c_locale_init(void) {
    padrig_c_locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
}

static inline void padrig_clocale_enter(padrig_clocale_t *g) {
    pthread_once(&padrig_c_once, padrig_c_locale_init);
    /* uselocale((locale_t)0) queries without changing if newlocale failed. */
    g->old = uselocale(padrig_c_locale ? padrig_c_locale : (locale_t)0);
}

static inline void padrig_clocale_leave(padrig_clocale_t *g) {
    uselocale(g->old);
}

#endif

#endif /* PADRIG_LOCALE_H */
