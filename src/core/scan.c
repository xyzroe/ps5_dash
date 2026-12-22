/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "scan.h"
#include "health.h"
#include "netif.h"
#include "svcprobe.h"
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

typedef struct { int fd, idx; long long deadline; } slot_t;

static int start_connect(int port, int *fd_out) {
    if (probe_port_is_never(port)) return -1;   /* LiveShell stop port: never connect */
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    struct sockaddr_in a;
    netif_sockaddr(&a, port);
    int rc = connect(fd, (struct sockaddr *)&a, sizeof a);
    if (rc == 0) { *fd_out = fd; return 1; }                 /* connected immediately */
    if (errno == EINPROGRESS) { *fd_out = fd; return 0; }
    close(fd);
    return -1;                                               /* refused at once */
}

static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

int scan_ports(const int *ports, int n, int conc, int timeout_ms, int *open_out, int max_open,
               volatile int *cancel, scan_progress_fn progress, void *arg, int pause_every, int pause_ms) {
    if (conc < 1) conc = 1;
    if (conc > SCAN_MAX_CONC) conc = SCAN_MAX_CONC;
    slot_t s[SCAN_MAX_CONC];
    struct pollfd pf[SCAN_MAX_CONC];
    int *found_idx = malloc(sizeof(int) * (size_t)(n > 0 ? n : 1));
    if (!found_idx) return -1;
    int active = 0, next = 0, done = 0, found = 0, last_report = 0, since_pause = 0;
    while ((next < n || active > 0) && !(cancel && *cancel)) {
        while (active < conc && next < n) {
            int fd = -1, idx = next++;
            int rc = (ports[idx] > 0 && ports[idx] < 65536) ? start_connect(ports[idx], &fd) : -1;
            since_pause++;
            if (rc == 1) { found_idx[found++] = idx; close(fd); done++; }
            else if (rc < 0) done++;
            else { s[active].fd = fd; s[active].idx = idx; s[active].deadline = health_now_ms() + timeout_ms; active++; }
            if (pause_every > 0 && since_pause >= pause_every) {
                since_pause = 0;
                struct timespec ts = { pause_ms / 1000, (long)(pause_ms % 1000) * 1000000L };
                nanosleep(&ts, NULL);
            }
        }
        if (active == 0) continue;
        long long now = health_now_ms(), wait = timeout_ms;
        for (int i = 0; i < active; i++) {
            pf[i].fd = s[i].fd; pf[i].events = POLLOUT; pf[i].revents = 0;
            if (s[i].deadline - now < wait) wait = s[i].deadline - now;
        }
        if (wait < 0) wait = 0;
        poll(pf, (nfds_t)active, (int)wait);
        now = health_now_ms();
        for (int i = 0; i < active;) {
            int fin = 0;
            if (pf[i].revents) {
                int e = 0; socklen_t el = sizeof e;
                if (!getsockopt(s[i].fd, SOL_SOCKET, SO_ERROR, &e, &el) && e == 0 && (pf[i].revents & POLLOUT)) found_idx[found++] = s[i].idx;
                fin = 1;
            } else if (now >= s[i].deadline) fin = 1;
            if (fin) {
                close(s[i].fd); done++;
                active--;
                s[i] = s[active]; pf[i] = pf[active];
            } else i++;
        }
        if (progress && done - last_report >= 512) { last_report = done; progress(done, n, found, arg); }
    }
    for (int i = 0; i < active; i++) close(s[i].fd);
    qsort(found_idx, (size_t)found, sizeof(int), cmp_int);
    for (int i = 0; i < found && i < max_open; i++) open_out[i] = ports[found_idx[i]];
    free(found_idx);
    if (progress) progress(done, n, found, arg);
    return found;
}
