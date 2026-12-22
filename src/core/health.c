/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "health.h"
#include "log.h"
#include "netif.h"
#include "registry.h"
#include "svcprobe.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

const char *health_state_name(int st) {
    switch (st) { case HS_CHECKING: return "checking"; case HS_ONLINE: return "online"; case HS_OFFLINE: return "offline"; default: return "unknown"; }
}

/* host tests shorten the wait (PS5DASH_START_MS); unset on the console */
static int start_ms(void) {
    const char *e = getenv("PS5DASH_START_MS");
    return e && atoi(e) > 0 ? atoi(e) : HEALTH_START_MS;
}

long long health_now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

const char *health_view(const health_t *h) {
    switch (h->phase) { case HP_STARTING: return "starting"; case HP_STOPPING: return "stopping"; case HP_FAILED: return "failed"; default: return health_state_name(h->state); }
}

void health_launch(health_t *h, long long now, int quiet) {
    h->phase = HP_STARTING; h->quiet = quiet; h->reason[0] = 0;
    h->state = HS_OFFLINE; h->rtt_ms = -1; h->fails = 0;
    h->strict = h->http_seen;
    h->phase_ms = now; h->deadline_ms = now + start_ms(); h->gone_ms = 0; h->seen = 0;
    h->next_ms = 0;
}
void health_launch_ack(health_t *h, long long now) { if (h->phase == HP_STARTING) h->deadline_ms = now + start_ms(); }
void health_launch_fail(health_t *h, const char *reason, long long now) {
    if (h->phase != HP_STARTING) return;
    h->phase = h->quiet ? HP_NONE : HP_FAILED;
    snprintf(h->reason, sizeof h->reason, "%s", h->quiet ? "" : reason);
    h->phase_ms = now; h->next_ms = now + HEALTH_FAST_MS;
}
void health_stop_begin(health_t *h, long long now) {
    h->phase = HP_STOPPING; h->reason[0] = 0; h->phase_ms = now; h->next_ms = now + HEALTH_FAST_MS / 2;
}
void health_stop_end(health_t *h, int ok, int stuck, long long now) {
    if (ok) {
        h->state = HS_OFFLINE; h->rtt_ms = -1; h->fails = 0; h->status = -1;
        h->strict = h->http_seen || stuck;
        if (h->proc == PROC_ALIVE) h->proc = PROC_ABSENT;       /* the watcher looks every 3 s only */
    }
    if (h->phase == HP_STOPPING) h->phase = HP_NONE;
    h->next_ms = now + HEALTH_FAST_MS;
}
void health_proc(health_t *h, int pid, long long now) {
    int fresh = h->proc != PROC_UNKNOWN && pid > h->pid;    /* not the first look: a process that was not there before */
    h->proc = pid > 0 ? PROC_ALIVE : PROC_ABSENT;
    if (fresh && h->phase == HP_NONE && h->state == HS_OFFLINE) health_launch(h, now, 1);
    if (h->phase == HP_STARTING) {
        if (pid > 0) { h->gone_ms = 0; h->seen = 1; }
        else if (h->seen && !h->gone_ms) h->gone_ms = now;
        else if (h->seen && now - h->gone_ms >= HEALTH_EXITED_MS) health_launch_fail(h, "exited", now);
    }
    h->pid = pid;
}

static const char *start_reason(const health_t *h) {
    if (h->status == 0) return "port_busy";                 /* strict: something accepts but does not answer */
    if (h->proc == PROC_ALIVE || h->status > 0) return "no_answer";
    if (h->proc == PROC_ABSENT) return h->seen ? "exited" : "no_process";
    return "timeout";
}

int health_step(health_t *h, int ok, int rtt_ms, int status, long long now_ms, int online_iv_s) {
    const char *old_view = health_view(h);
    int old = h->state, force = h->force;
    h->status = status; h->force = 0;
    if (ok && h->strict && status == 0) ok = 0;
    if (ok && h->phase == HP_STOPPING) h->next_ms = now_ms + HEALTH_FAST_MS;   /* the stop job decides when it is over */
    else if (ok) {
        h->state = HS_ONLINE; h->fails = 0; h->rtt_ms = rtt_ms;
        h->phase = HP_NONE; h->strict = 0; h->reason[0] = 0;
        if (status > 0) h->http_seen = 1;
        h->next_ms = now_ms + (long long)online_iv_s * 1000;
    } else if (h->phase == HP_STARTING) {
        h->next_ms = now_ms + HEALTH_FAST_MS;
        if (now_ms >= h->deadline_ms) { health_launch_fail(h, start_reason(h), now_ms); h->next_ms = now_ms + (long long)online_iv_s * 1000; }
    } else if (h->phase == HP_STOPPING) {
        h->next_ms = now_ms + HEALTH_FAST_MS;
        if (status == -1) { h->state = HS_OFFLINE; h->rtt_ms = -1; h->phase = HP_NONE; }   /* port closed: offline at once */
    } else if (h->phase == HP_FAILED && !force) {
        h->next_ms = now_ms + (long long)online_iv_s * 1000;     /* a very slow start still turns online */
    } else if (force) {
        h->state = HS_OFFLINE; h->rtt_ms = -1; h->phase = HP_NONE; h->reason[0] = 0; h->fails++;
        h->next_ms = now_ms + (long long)HEALTH_OFFLINE_S * 1000;
    } else {
        h->fails++;
        if (old == HS_ONLINE && h->fails < 2) h->next_ms = now_ms + HEALTH_RETRY_MS;     /* hysteresis: retry once */
        else { h->state = HS_OFFLINE; h->rtt_ms = -1; h->next_ms = now_ms + (long long)HEALTH_OFFLINE_S * 1000; }
    }
    return old != h->state || old_view != health_view(h);
}

/* GET <path>; only the status line is read (streaming/large pages must not time out), then the socket is closed.
   Robust for non-HTTP services (owner, ux3): refused / connect timeout -> offline; connection accepted and a valid
   HTTP status line -> by code (expect list, else < 500); accepted but no HTTP (FTP banner, TLS alert, binary,
   silence until the read window ends, close or reset) -> online with status 0. */
int health_check_http(int port, const char *path, const int *expect, int nexpect, int timeout_ms, int *rtt_ms, int *status) {
    long long t0 = health_now_ms(), deadline = t0 + timeout_ms;
    *rtt_ms = -1; *status = -1;
    if (probe_port_is_never(port)) return 0;   /* LiveShell stop port: never connect */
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
    int rc = 0, n = 0;
    pthread_attr_init(&at); pthread_attr_setstacksize(&at, 128 * 1024);
    for (int i = 0; i < HEALTH_WORKERS; i++) {
        int e = pthread_create(&th, &at, health_thread, (void *)quit);
        if (e) { rc = e; continue; }
        pthread_detach(th); n++;
    }
    pthread_attr_destroy(&at);
    lg("health: %d of %d threads started%s", n, HEALTH_WORKERS, rc ? " (pthread_create failed)" : "");
    return n ? 0 : -1;
}
