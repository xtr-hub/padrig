/* backend_socket.h: socket plumbing shared by the udp and inject backends.
 * Winsock needs explicit startup and closesocket; POSIX sockets are plain fds. */
#ifndef PADRIG_BACKEND_SOCKET_H
#define PADRIG_BACKEND_SOCKET_H

#include <stdio.h>
#include <string.h>

#ifdef _WIN32

#include <winsock2.h>
#include <ws2tcpip.h>

typedef SOCKET padrig_socket_t;
#define PADRIG_SOCKET_INVALID INVALID_SOCKET
#define PADRIG_SOCKET_EINTR WSAEINTR

static inline int padrig_socket_startup(void) {
    WSADATA wsa;
    return WSAStartup(MAKEWORD(2, 2), &wsa) == 0 ? 0 : -1;
}

static inline void padrig_socket_cleanup(void) {
    WSACleanup();
}

static inline int padrig_socket_close(padrig_socket_t fd) {
    return closesocket(fd);
}

static inline int padrig_socket_error(void) {
    return WSAGetLastError();
}

static inline const char *padrig_socket_strerror(int code, char *buf, size_t cap) {
    /* FormatMessageA yields the ANSI code page (GBK on Chinese Windows), which
     * mojibakes on a UTF-8 terminal; take the wide message and convert to UTF-8. */
    wchar_t wbuf[128];
    DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                             NULL, (DWORD)code, 0, wbuf,
                             (DWORD)(sizeof(wbuf) / sizeof(wbuf[0])), NULL);
    if (n == 0) {
        snprintf(buf, cap, "winsock error %d", code);
        return buf;
    }
    while (n > 0 && (wbuf[n - 1] == L'\n' || wbuf[n - 1] == L'\r')) --n;
    wbuf[n] = L'\0';
    if (WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, buf, (int)cap, NULL, NULL) == 0)
        snprintf(buf, cap, "winsock error %d", code);
    return buf;
}

#else

#include <errno.h>
#include <unistd.h>

typedef int padrig_socket_t;
#define PADRIG_SOCKET_INVALID (-1)
#define PADRIG_SOCKET_EINTR EINTR

static inline int padrig_socket_startup(void) {
    return 0;
}

static inline void padrig_socket_cleanup(void) {
}

static inline int padrig_socket_close(padrig_socket_t fd) {
    return close(fd);
}

static inline int padrig_socket_error(void) {
    return errno;
}

static inline const char *padrig_socket_strerror(int code, char *buf, size_t cap) {
    (void)buf;
    (void)cap;
    return strerror(code);
}

#endif

#endif /* PADRIG_BACKEND_SOCKET_H */
