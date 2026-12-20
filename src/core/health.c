/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "health.h"
#include "log.h"
#include "netif.h"
#include "registry.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

const char *health_state_name(int st) {
    switch (st) { case HS_CHECKING: return "checking"; case HS_ONLINE: return "online"; case HS_OFFLINE: return "offline"; default: return "unknown"; }
}

long long health_now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int health_step(health_t *h, int ok, int rtt_ms, int status, long long now_ms, int online_iv_s) {
    int old = h->state;
    h->status = status;
    if (ok) {
        h->state = HS_ONLINE; h->fails = 0; h->rtt_ms = rtt_ms;
        h->next_ms = now_ms + (long long)online_iv_s * 1000;
    } else {
        h->fails++;
        if (old == HS_ONLINE && h->fails < 2) h->next_ms = now_ms + HEALTH_RETRY_MS;     /* hysteresis: retry once */
        else { h->state = HS_OFFLINE; h->rtt_ms = -1; h->next_ms = now_ms + (long long)HEALTH_OFFLINE_S * 1000; }
    }
    return old != h->state;
}

/* GET <path>; only the status line is read (streaming/large pages must not time out), then the socket is closed.
   Robust for non-HTTP services (owner, ux3): refused / connect timeout -> offline; connection accepted and a valid
   HTTP status line -> by code (expect list, else < 500); accepted but no HTTP (FTP banner, TLS alert, binary,
   silence until the read window ends, close or reset) -> online with status 0. */
int health_check_http(int port, const char *path, const int *expect, int nexpect, int timeout_ms, int *rtt_ms, int *status) {
    long long t0 = health_now_ms(), deadline = t0 + timeout_ms;
    *rtt_ms = -1; *status = -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return 0;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    netif_sockaddr(&a, port);
    struct pollfd pf = { fd, POLLOUT, 0 };
    char buf[256]; size_t got = 0;
    int st = -1, accepted = 0;
    long long t_conn = 0;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) && errno != EINPROGRESS) goto out;
    if (poll(&pf, 1, (int)(deadline - health_now_ms())) != 1) { st = -2; goto out; }
    int e = 0; socklen_t el = sizeof e;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &el) || e) goto out;
    accepted = 1; t_conn = health_now_ms();
    st = 0;
    char hip[48]; netif_ip(hip, sizeof hip);
    int n = snprintf(buf, sizeof buf, "GET %s HTTP/1.1\r\nHost: %s:%d\r\nUser-Agent: ps5-dash-health\r\nConnection: close\r\n\r\n", path, hip, port);
    if (n <= 0 || (size_t)n >= sizeof buf || send(fd, buf, (size_t)n, 0) != n) goto out;   /* peer closed: still accepted */
    while (got < sizeof buf - 1) {
        long long left = deadline - health_now_ms();
        pf.events = POLLIN;
        if (left <= 0 || poll(&pf, 1, (int)left) != 1) break;
        ssize_t r = recv(fd, buf + got, sizeof buf - 1 - got, 0);
        if (r < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (r <= 0) break;
        got += (size_t)r; buf[got] = 0;
        if (memcmp(buf, "HTTP/1.", got < 7 ? got : 7)) break;          /* not HTTP */
        if (strstr(buf, "\r\n") || got >= 12) {
            int code = 0;
            if (got >= 12 && sscanf(buf + 9, "%3d", &code) == 1 && code >= 100 && code <= 599) st = code;
            break;
        }
    }
out:
    close(fd);
    *status = st;
    if (!accepted) return 0;
    int ok = st == 0 || (!nexpect && st < 500);
    for (int i = 0; i < nexpect; i++) if (expect[i] == st) ok = 1;
    if (ok) *rtt_ms = (int)(t_conn - t0);
    return ok;
}

static void *health_thread(void *arg) {
    volatile int *quit = arg;
    lg("health: thread started");
    while (!*quit) {
        reg_job_t job;
        long long now = health_now_ms();
        if (!registry_next_due(now, &job)) { usleep(200 * 1000); continue; }
        int rtt = -1, status = 0, ok;
        ok = health_check_http(job.port, job.path, job.expect, job.nexpect, HEALTH_TIMEOUT_MS, &rtt, &status);
        registry_report(job.id, job.gen, ok, rtt, status, health_now_ms());
    }
    return NULL;
}

int health_start(volatile int *quit) {
    pthread_t th; pthread_attr_t at;
    pthread_attr_init(&at); pthread_attr_setstacksize(&at, 128 * 1024);
    int rc = pthread_create(&th, &at, health_thread, (void *)quit);
    pthread_attr_destroy(&at);
    if (rc) { lg("health: pthread_create failed (%d)", rc); return -1; }
    pthread_detach(th);
    return 0;
}
