/* padrig_file.h: fopen that takes a UTF-8 path on every platform. Windows fopen
 * interprets the path in the ANSI code page, so a UTF-8 path from wmain misses
 * non-ASCII files; _wfopen takes the wide form. POSIX fopen takes bytes as-is. */
#ifndef PADRIG_FILE_H
#define PADRIG_FILE_H

#include <errno.h>
#include <stdio.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdlib.h>
static inline FILE *padrig_fopen(const char *path, const char *mode) {
    /* MB_ERR_INVALID_CHARS fails closed on malformed UTF-8 instead of silently
     * substituting U+FFFD and opening a different file than the caller named. */
    int wn = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    int mn = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, mode, -1, NULL, 0);
    /* Invalid UTF-8: fail closed with a real errno so the caller's strerror is not
     * a misleading "No error". */
    if (wn <= 0 || mn <= 0) { errno = EILSEQ; return NULL; }
    wchar_t *wp = malloc((size_t)wn * sizeof(wchar_t));
    wchar_t *wm = malloc((size_t)mn * sizeof(wchar_t));
    FILE *fp = NULL;
    if (wp && wm) {
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wp, wn);
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, mode, -1, wm, mn);
        fp = _wfopen(wp, wm);
    }
    free(wp);
    free(wm);
    return fp;
}
#else
static inline FILE *padrig_fopen(const char *path, const char *mode) {
    return fopen(path, mode);
}
#endif

#endif /* PADRIG_FILE_H */