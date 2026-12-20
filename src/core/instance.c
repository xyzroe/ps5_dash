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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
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

static int ask_quit(int port) {
    char body[128];
    const char *h = "X-PS5Dash-Request: 1\r\n";
    int st = net_http_req_at(htonl(INADDR_LOOPBACK), "POST", port, "/api/v1/shutdown", h, 1500, body, sizeof body);
    in_addr_t ia = netif_addr();
    if ((st < 200 || st >= 300) && ia && ia != htonl(INADDR_LOOPBACK))
        st = net_http_req_at(ia, "POST", port, "/api/v1/shutdown", h, 1500, body, sizeof body);
    lg("instance: shutdown request to port %d -> %d", port, st);
    return st >= 200 && st < 300;
}

static const char *stat_name(int st) {
    static const char *const n[] = { "?", "idle", "run", "sleep", "STOP", "zombie", "wait", "lock" };
    return st >= 0 && st <= 7 ? n[st] : "?";
}

/* one log line per peer: pid, ppid, ki_stat, ki_flag, threads, name. 12.60: stat 4 (STOP) without a reply on the port
   = a copy inside exit()/crash dump (P_STOPPED_SINGLE): its sockets stay open until the stuck thread returns, and
   neither SIGTERM nor SIGKILL can make it finish. Returns the number of peers in stat 4. */
int instance_log_peer(int pid, const char *when) {
    int ppid = 0, st = 0, nt = 0; long fl = 0; char name[64] = "";
    if (plat_proc_info(pid, &ppid, &st, &fl, &nt, name, sizeof name)) { lg("instance: peer pid %d %s: gone", pid, when); return 0; }
    if (st == 5) { lg("instance: peer pid %d %s: gone (zombie)", pid, when); return 0; }
    lg("instance: peer pid %d %s: still present, ppid %d stat %d (%s) flag 0x%lx threads %d name %s", pid, when, ppid, st, stat_name(st), fl, nt, name);
    return st == 4;
}

/* only OLDER copies (smaller pid; pids grow on the console) are ours to stop: copies started in a row must not
   kill the newer one from inside their own take-over loop */
/* 1 if `anc` is `pid` itself or one of its ancestors (ki_ppid chain, at most 32 steps) */
static int is_ancestor(int anc, int pid) {
    for (int i = 0; i < 32 && pid > 1; i++) {
        if (pid == anc) return 1;
        int ppid = 0, st = 0, nt = 0; long fl = 0; char nm[32];
        if (plat_proc_info(pid, &ppid, &st, &fl, &nt, nm, sizeof nm) || ppid == pid) return 0;
        pid = ppid;
    }
    return 0;
}

/* never ourselves, our parents (a loader/wrapper process may carry our name) or our children */
static int older_peers(int *pids, int max) {
    int all[16], n = plat_peer_pids(all, 16), k = 0, self = (int)getpid();
    if (n < 0) return n;
    for (int i = 0; i < n && k < max; i++) {
        if (all[i] == self || all[i] >= self) continue;
        if (is_ancestor(all[i], self)) { lg("instance: pid %d carries our name but is our parent: not touched", all[i]); continue; }
        if (is_ancestor(self, all[i])) { lg("instance: pid %d is our child: not touched", all[i]); continue; }
        pids[k++] = all[i];
    }
    return k;
}

static volatile int *g_quitp;
void instance_set_quit(volatile int *q) { g_quitp = q; }
static int quitting(void) { return g_quitp && *g_quitp; }

static char g_busy_reason[160];
const char *instance_busy_reason(void) { return g_busy_reason; }

static int signal_peers(int sig) {
    int pids[16], n = older_peers(pids, 16);
    for (int i = 0; i < n; i++) {
        instance_log_peer(pids[i], "before");
        if (sig == SIGTERM) lg("instance: SIGCONT to peer pid %d -> %d", pids[i], plat_kill(pids[i], SIGCONT));
        int r = plat_kill(pids[i], sig);
        lg("instance: signal %d to peer pid %d -> %d (errno %d)", sig, pids[i], r, r ? errno : 0);
    }
    if (n > 0) {
        sleep_ms(500);
        for (int i = 0; i < n; i++) instance_log_peer(pids[i], "500 ms after the signal");
        if (sig == SIGKILL) sleep_ms(1500);
        for (int i = 0; i < n && sig == SIGKILL; i++)
            if (instance_log_peer(pids[i], "2 s after SIGKILL"))
                lg("instance: peer pid %d is still there STOPPED after SIGKILL: a thread is stuck in a system call (Transmission-PS5 "
                   "sees the same); it stays in the process list until the console restarts. Its port frees when the kernel "
                   "closes its sockets; until then a fallback port is used and the base port is taken back", pids[i]);
    }
    return n;
}

int instance_acquire(int base, int span, int *port, int *took_over) {
    *took_over = 0;
    int pids[16], peers = older_peers(pids, 16);             /* -1 = no process list (host) */
    int fd = http_listen(base), busy = fd < 0 && errno == EADDRINUSE;
    if (fd >= 0 && peers <= 0) { *port = base; return fd; }
    int who = WHO_UNKNOWN;
    if (busy) {
        who = instance_identify(base, 2, 1500);
        lg("instance: port %d busy, holder %s, %d other ps5-dash process(es)", base, instance_who_name(who), peers);
        if (who == WHO_OURS) {   /* HTTP shutdown first: the old copy releases the port itself (< 1 s); signals are the fallback */
            *took_over = 1;
            if (ask_quit(base)) {
                int w = 0;
                for (; w < 1500 && fd < 0 && !quitting(); w += 100) { sleep_ms(100); fd = http_listen(base); }
                lg("instance: port %d %s %d ms after the shutdown request", base, fd >= 0 ? "free" : "still busy", w);
            }
        }
        else if (peers <= 0) {   /* not a named copy of ours (an old build runs as "payload.elf", or a foreign server) */
            snprintf(g_busy_reason, sizeof g_busy_reason, "port %d is held by %s (not a named ps5-dash copy, e.g. an old "
                     "build running as payload.elf); not touched - restart the console to free it", base,
                     who == WHO_FOREIGN ? "another server" : "a process that does not answer");
            lg("instance: %s", g_busy_reason);
        }
    } else if (fd >= 0) lg("instance: %d other ps5-dash process(es) on other ports", peers);
    if (peers > 0) { *took_over = 1; signal_peers(SIGTERM); }  /* SIGTERM = graceful quit (handler in main.c) */
    if (who == WHO_OURS || peers > 0) {
        int waited = 0, killed = 0, left = peers;
        long t0 = now_ms();
        const int limit = 8000;
        while (waited < limit && (fd < 0 || (left > 0 && !killed))) {   /* port ours + peers killed: done */
            if (quitting()) { lg("instance: a newer copy asked us to quit during the take-over"); if (fd >= 0) close(fd); return -1; }
            sleep_ms(100); waited = (int)(now_ms() - t0);   /* wall clock: the process list itself takes time */
            if (fd < 0) fd = http_listen(base);
            if (peers > 0) left = older_peers(pids, 16);
            if (!killed && waited >= (peers > 0 ? 3000 : 4000) && (left > 0 || fd < 0)) {
                killed = 1;
                if (signal_peers(SIGKILL) == 0 && who == WHO_OURS && fd < 0) lg("instance: holder of %d is not a named copy", base);
            }
        }
        if (fd >= 0) { lg("instance: port %d taken after %d ms (%d peer(s) left)", base, waited, left > 0 ? left : 0); *port = base; return fd; }
        int pl[16], k = older_peers(pl, 16);
        for (int i = 0; i < k; i++) instance_log_peer(pl[i], "after the wait");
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
