/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "instance.h"
#include "http.h"
#include "log.h"
#include "netclient.h"
#include "netif.h"
#include "platform.h"
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void sleep_ms(int ms) { struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&ts, NULL); }

const char *instance_who_name(int who) { return who == WHO_OURS ? "ps5-dash" : who == WHO_FOREIGN ? "foreign" : "unknown"; }

/* one GET /api/v1/info to loopback, then to the interface address (an old copy may answer only on one of them) */
static int ask(in_addr_t a, int port, int tmo) {
    char body[768];
    int st = net_http_req_at(a, "GET", port, "/api/v1/info", NULL, tmo, body, sizeof body);
    if (st == 200 && strstr(body, "ps5-dash")) return WHO_OURS;
    if (st == 503) return WHO_UNKNOWN;       /* our server answers 503 "busy" when all workers are taken */
    if (st > 0 || st == -3) return WHO_FOREIGN;
    return WHO_UNKNOWN;                      /* refused / timeout */
}

int instance_identify(int port, int rounds, int tmo_ms) {
    int who = WHO_UNKNOWN;
    for (int r = 0; r < rounds && who == WHO_UNKNOWN; r++) {
        who = ask(htonl(INADDR_LOOPBACK), port, tmo_ms);
        in_addr_t ia = netif_addr();
        if (who == WHO_UNKNOWN && ia && ia != htonl(INADDR_LOOPBACK)) who = ask(ia, port, tmo_ms);
    }
    return who;
}

static void ask_quit(int port) {
    char body[128];
    const char *h = "X-PS5Dash-Request: 1\r\n";
    int st = net_http_req_at(htonl(INADDR_LOOPBACK), "POST", port, "/api/v1/shutdown", h, 1500, body, sizeof body);
    in_addr_t ia = netif_addr();
    if ((st < 200 || st >= 300) && ia && ia != htonl(INADDR_LOOPBACK))
        st = net_http_req_at(ia, "POST", port, "/api/v1/shutdown", h, 1500, body, sizeof body);
    lg("instance: shutdown request to port %d -> %d", port, st);
}

static int signal_peers(int sig) {
    int pids[16], n = plat_peer_pids(pids, 16);
    for (int i = 0; i < n; i++) {
        if (sig == SIGTERM) plat_kill(pids[i], SIGCONT);     /* 12.60: old copies were found STOPPED (stat 4) */
        int r = plat_kill(pids[i], sig);
        lg("instance: signal %d to peer pid %d -> %d", sig, pids[i], r);
    }
    return n;
}

int instance_acquire(int base, int span, int *port, int *took_over) {
    *took_over = 0;
    int pids[16], peers = plat_peer_pids(pids, 16);          /* -1 = no process list (host) */
    int fd = http_listen(base), busy = fd < 0 && errno == EADDRINUSE;
    if (fd >= 0 && peers <= 0) { *port = base; return fd; }
    int who = WHO_UNKNOWN;
    if (busy) {
        who = instance_identify(base, 2, 1500);
        lg("instance: port %d busy, holder %s, %d other ps5-dash process(es)", base, instance_who_name(who), peers);
        if (who == WHO_OURS) { *took_over = 1; ask_quit(base); }
    } else if (fd >= 0) lg("instance: %d other ps5-dash process(es) on other ports", peers);
    if (peers > 0) { *took_over = 1; signal_peers(SIGTERM); }  /* SIGTERM = graceful quit (handler in main.c) */
    if (who == WHO_OURS || peers > 0) {
        int waited = 0, killed = 0, left = peers;
        const int limit = 8000;
        while (waited < limit && (fd < 0 || left > 0)) {
            sleep_ms(100); waited += 100;
            if (fd < 0) fd = http_listen(base);
            if (peers > 0) left = plat_peer_pids(pids, 16);
            if (!killed && waited >= (peers > 0 ? 3000 : 4000) && (left > 0 || fd < 0)) {
                killed = 1;
                if (signal_peers(SIGKILL) == 0 && who == WHO_OURS && fd < 0) lg("instance: holder of %d is not a named copy", base);
            }
        }
        if (fd >= 0) { lg("instance: port %d taken after %d ms (%d peer(s) left)", base, waited, left > 0 ? left : 0); *port = base; return fd; }
        lg("instance: port %d still busy after %d ms", base, waited);
    }
    if (fd >= 0) { *port = base; return fd; }
    for (int p = base + 1; p <= base + span; p++) {
        fd = http_listen(p);
        if (fd >= 0) { *port = p; return fd; }
    }
    return -1;
}

/* ---- reclaim: running on a fallback port, take the base port as soon as it is free ---- */
typedef struct { int base; http_server_t *srv; void (*cb)(int); volatile int *quit; } reclaim_t;

static void *reclaim_thread(void *arg) {
    reclaim_t *r = arg;
    while (!*r->quit) {
        for (int i = 0; i < 30 && !*r->quit; i++) sleep_ms(100);   /* every ~3 s */
        if (*r->quit) break;
        int fd = http_listen(r->base);
        if (fd < 0) continue;
        lg("instance: base port %d is free again, moving from %d", r->base, r->srv->port);
        http_swap_listen(r->srv, fd, r->base);
        if (r->cb) r->cb(r->base);
        break;
    }
    free(r);
    return NULL;
}

int instance_reclaim_start(int base, http_server_t *srv, void (*on_moved)(int port), volatile int *quit) {
    reclaim_t *r = malloc(sizeof *r);
    if (!r) return -1;
    r->base = base; r->srv = srv; r->cb = on_moved; r->quit = quit;
    pthread_t t;
    if (pthread_create(&t, NULL, reclaim_thread, r)) { free(r); return -1; }
    pthread_detach(t);
    return 0;
}
