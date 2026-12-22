/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netclient.h"
#include "netif.h"
#include "svcprobe.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static long now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int net_http_split(const char *raw, size_t len, const char **body) {
    int code = 0;
    if (len < 12 || memcmp(raw, "HTTP/1.", 7) || sscanf(raw + 9, "%3d", &code) != 1 || code < 100) return -3;
    const char *e = NULL;
    for (size_t i = 0; i + 3 < len; i++)
        if (!memcmp(raw + i, "\r\n\r\n", 4)) { e = raw + i + 4; break; }
    if (!e) return -3;
    *body = e;
    return code;
}

int net_http_req(const char *method, int port, const char *path, const char *extra_headers, int timeout_ms, char *body, size_t cap) {
    return net_http_req_at(netif_addr(), method, port, path, extra_headers, timeout_ms, body, cap);
}

int net_http_req_at(in_addr_t addr, const char *method, int port, const char *path, const char *extra_headers, int timeout_ms, char *body, size_t cap) {
    if (cap) body[0] = 0;
    long deadline = now_ms() + timeout_ms;
    if (probe_port_is_never(port)) return -1;   /* LiveShell stop port: never connect */
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = addr;
    int rc = -1;
    char *raw = NULL;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) && errno != EINPROGRESS) goto out;
    struct pollfd pf = { fd, POLLOUT, 0 };
    long left = deadline - now_ms();
    if (left <= 0 || poll(&pf, 1, (int)left) <= 0) { rc = -2; goto out; }
    int err = 0; socklen_t el = sizeof err;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) || err) goto out;
    char req[640], hip[48];
    netif_ip(hip, sizeof hip);
    int n = snprintf(req, sizeof req, "%s %s HTTP/1.1\r\nHost: %s:%d\r\n%sContent-Length: 0\r\nConnection: close\r\n\r\n",
                     method, path, hip, port, extra_headers ? extra_headers : "");
    if (n < 0 || (size_t)n >= sizeof req) { rc = -3; goto out; }
    for (int off = 0; off < n;) {
        pf.events = POLLOUT; left = deadline - now_ms();
        if (left <= 0 || poll(&pf, 1, (int)left) <= 0) { rc = -2; goto out; }
        ssize_t w = send(fd, req + off, (size_t)(n - off), 0);
        if (w < 0) { if (errno == EAGAIN || errno == EINTR) continue; goto out; }
        off += (int)w;
    }
    size_t rcap = 64 * 1024, got = 0;
    raw = malloc(rcap + 1);
    if (!raw) goto out;
    for (;;) {
        pf.events = POLLIN; left = deadline - now_ms();
        if (left <= 0 || poll(&pf, 1, (int)left) <= 0) { rc = got ? -3 : -2; if (!got) goto out; break; }
        ssize_t r = recv(fd, raw + got, rcap - got, 0);
        if (r < 0) { if (errno == EAGAIN || errno == EINTR) continue; break; }
        if (r == 0) break;
        got += (size_t)r;
        if (got == rcap) break;
    }
    raw[got] = 0;
    const char *b = NULL;
    rc = net_http_split(raw, got, &b);
    if (rc > 0 && cap) { snprintf(body, cap, "%s", b); }
out:
    free(raw);
    close(fd);
    return rc;
}
