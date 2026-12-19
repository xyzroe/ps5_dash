/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "instance.h"
#include "http.h"
#include "log.h"
#include "netclient.h"
#include <errno.h>
#include <string.h>
#include <time.h>

static void sleep_ms(int ms) { struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&ts, NULL); }

int instance_acquire(int base, int span, int *port, int *took_over) {
    *took_over = 0;
    int fd = http_listen(base);
    if (fd >= 0) { *port = base; return fd; }
    if (errno == EADDRINUSE) {
        char body[512];
        int st = net_http_req("GET", base, "/api/v1/info", NULL, 1500, body, sizeof body);
        if (st == 200 && strstr(body, "\"app\":\"ps5-dash")) {
            lg("instance: port %d held by an older ps5-dash, asking it to quit", base);
            net_http_req("POST", base, "/api/v1/shutdown", "X-PS5Dash-Request: 1\r\n", 1500, body, sizeof body);
            *took_over = 1;
            for (int i = 0; i < 40; i++) {           /* up to ~4 s */
                sleep_ms(100);
                fd = http_listen(base);
                if (fd >= 0) { *port = base; return fd; }
            }
            lg("instance: older copy did not release port %d", base);
        } else {
            lg("instance: port %d held by another service (status %d)", base, st);
        }
    }
    for (int p = base + 1; p <= base + span; p++) {
        fd = http_listen(p);
        if (fd >= 0) { *port = p; return fd; }
    }
    return -1;
}
