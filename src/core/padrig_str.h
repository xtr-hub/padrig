/* padrig_str.h: render untrusted text safely in diagnostics. Control bytes
 * (C0 and DEL) become \xHH so a crafted scenario or endpoint reply cannot inject
 * newlines or terminal escapes into error output; printable UTF-8 passes through
 * so international button names and messages stay readable. */
#ifndef PADRIG_STR_H
#define PADRIG_STR_H

#include <stddef.h>
#include <stdio.h>
#include <string.h>

static inline void padrig_escape_n(const char *src, size_t srclen, char *dst, size_t cap) {
    if (cap == 0) return;
    size_t used = 0;
    for (size_t k = 0; k < srclen; ++k) {
        unsigned char c = (unsigned char)src[k];
        char tmp[5];
        int n;
        if (c >= 0x20 && c != 0x7F) {
            tmp[0] = (char)c;
            n = 1;
        } else {
            n = snprintf(tmp, sizeof(tmp), "\\x%02x", (unsigned)c);
        }
        if (used + (size_t)n + 1 > cap) break;
        for (int i = 0; i < n; ++i) dst[used++] = tmp[i];
    }
    dst[used] = '\0';
}

static inline void padrig_escape(const char *src, char *dst, size_t cap) {
    padrig_escape_n(src, strlen(src), dst, cap);
}

#endif /* PADRIG_STR_H */