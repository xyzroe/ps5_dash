/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "life.h"
#include "health.h"
#include "log.h"
#include "registry.h"
#include "sse.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ---- history ---- */
static pthread_mutex_t ev_mu = PTHREAD_MUTEX_INITIALIZER;     /* leaf lock: taken with the registry lock held */
static struct { long long at; char tile[40], event[12], text[120]; } g_ev[LIFE_EVENTS];
static unsigned g_nev;

void life_event(const char *tile, const char *event, const char *fmt, ...) {
    char text[120];
    va_list ap; va_start(ap, fmt); vsnprintf(text, sizeof text, fmt, ap); va_end(ap);
    pthread_mutex_lock(&ev_mu);
    unsigned i = g_nev++ % LIFE_EVENTS;
    g_ev[i].at = (long long)time(NULL);
    snprintf(g_ev[i].tile, sizeof g_ev[i].tile, "%s", tile);
    snprintf(g_ev[i].event, sizeof g_ev[i].event, "%s", event);
    snprintf(g_ev[i].text, sizeof g_ev[i].text, "%s", text);
    pthread_mutex_unlock(&ev_mu);
    lg("lifecycle: %s %s", tile, text);
}

void life_events_json(jbuf_t *j) {
    pthread_mutex_lock(&ev_mu);
    jb_arr_begin(j);
    for (unsigned k = g_nev > LIFE_EVENTS ? g_nev - LIFE_EVENTS : 0; k < g_nev; k++) {
        unsigned i = k % LIFE_EVENTS;
        jb_val_comma(j); jb_obj_begin(j);
        jb_kv_int(j, "at", g_ev[i].at); jb_kv_str(j, "tile", g_ev[i].tile);
        jb_kv_str(j, "event", g_ev[i].event); jb_kv_str(j, "text", g_ev[i].text);
        jb_obj_end(j);
    }
    jb_arr_end(j);
    pthread_mutex_unlock(&ev_mu);
}

/* ---- launch ---- */
static void do_launch(health_t *h, void *arg) { (void)arg; health_launch(h, health_now_ms(), 0); }
static void do_ack(health_t *h, void *arg) { (void)arg; health_launch_ack(h, health_now_ms()); }
static void do_fail(health_t *h, void *arg) { health_launch_fail(h, arg, health_now_ms()); }

void life_launch(const char *tile) {
    life_event(tile, "launch", "launch -> starting");
    registry_life(tile, do_launch, NULL);
}

void life_launch_result(const char *tile, const char *code, int ms) {
    /* no (readable) answer says nothing about the payload: keep watching */
    int unsure = code && (!strcmp(code, "pm_timeout") || !strcmp(code, "pm_bad_reply"));
    if (code && !unsure) registry_life(tile, do_fail, (void *)code);
    else {
        life_event(tile, "launched", unsure ? "Payload Manager: %s after %d ms, still watching" : "Payload Manager: %s after %d ms", code ? code : "started", ms);
        registry_life(tile, do_ack, NULL);
    }
}

/* ---- stop jobs ---- */
typedef struct {
    int used, done, detached;
    char tile[40], pattern[96], path[128];
    int port;
    unsigned seq;
    pstop_res_t res;
} job_t;
static pthread_mutex_t jmu = PTHREAD_MUTEX_INITIALIZER;
static job_t g_job[LIFE_JOBS];
static unsigned g_seq;

int life_stopping(const char *tile) {
    int r = 0;
    pthread_mutex_lock(&jmu);
    for (int i = 0; i < LIFE_JOBS; i++) r |= g_job[i].used && !g_job[i].done && !strcmp(g_job[i].tile, tile);
    pthread_mutex_unlock(&jmu);
    return r;
}

static void do_stop(health_t *h, void *arg) { (void)arg; health_stop_begin(h, health_now_ms()); }
static void do_stop_end(health_t *h, void *arg) { const pstop_res_t *r = arg; health_stop_end(h, !r->err, r->stuck, health_now_ms()); }

static void stop_event(const job_t *b) {
    jbuf_t j; jb_init(&j);
    char id[16]; snprintf(id, sizeof id, "s%u", b->seq);
    jb_obj_begin(&j);
    jb_kv_str(&j, "id", id); jb_kv_str(&j, "tile", b->tile); jb_kv_str(&j, "action", "stop");
    jb_kv_str(&j, "status", b->res.err ? "error" : "done"); jb_kv_int(&j, "elapsed_s", b->res.ms / 1000);
    jb_kv_str(&j, "code", b->res.err);
    jb_obj_end(&j);
    if (!j.oom) sse_publish("task", j.buf);
    jb_free(&j);
}

static void *stop_thread(void *arg) {
    job_t *b = arg;
    pstop_res_t r;
    pstop_run(b->pattern, &r);
    if (!r.err && b->port > 0) {
        /* the port must be closed too; the sockets of a leftover process may still accept, but nobody answers */
        int rtt, st = 0;
        for (int i = 0; i < 10; i++) {
            health_check_http(b->port, b->path, NULL, 0, 500, &rtt, &st);
            if (st < 0 || (st == 0 && r.stuck)) break;
            usleep(200 * 1000);
        }
        if (st > 0 || (st == 0 && !r.stuck)) r.err = r.matched ? "stop_failed" : "no_process";   /* something else serves this port */
    }
    if (r.err) life_event(b->tile, "stop_failed", "stop: %s (%d matched, %d stopped, %d stuck, %d ms)", r.err, r.matched, r.stopped, r.stuck, r.ms);
    else if (!r.matched) life_event(b->tile, "stopped", "stop: nothing was running%s", r.stuck ? " (leftover process, state 4)" : "");
    else life_event(b->tile, "stopped", "stop: %d stopped (%d by SIGKILL, %d stuck in exit) in %d ms", r.stopped, r.killed, r.stuck, r.ms);
    pthread_mutex_lock(&jmu);
    b->res = r;
    b->done = 1;
    int detached = b->detached;
    pthread_mutex_unlock(&jmu);
    registry_life(b->tile, do_stop_end, &r);
    registry_touch(b->tile);                  /* actions may change even if the state does not */
    if (detached) stop_event(b);
    pthread_mutex_lock(&jmu);
    b->done = 2;
    if (detached) b->used = 0;
    pthread_mutex_unlock(&jmu);
    return NULL;
}

int life_stop(const char *tile, const char *pattern, int port, const char *path, int wait_ms, pstop_res_t *res) {
    job_t *b = NULL;
    int dup = 0;
    pthread_mutex_lock(&jmu);
    for (int i = 0; i < LIFE_JOBS; i++) {
        if (g_job[i].used) dup |= !strcmp(g_job[i].tile, tile);
        else if (!b) b = &g_job[i];
    }
    if (dup) b = NULL;
    if (b) {
        memset(b, 0, sizeof *b);
        b->used = 1; b->port = port; b->seq = ++g_seq;
        snprintf(b->tile, sizeof b->tile, "%s", tile); snprintf(b->pattern, sizeof b->pattern, "%s", pattern);
        snprintf(b->path, sizeof b->path, "%s", path && path[0] ? path : "/");
    }
    pthread_mutex_unlock(&jmu);
    if (!b) return -1;
    life_event(tile, "stop", "stop (%s) -> stopping", pattern);
    registry_life(tile, do_stop, NULL);
    pthread_t th; pthread_attr_t at;
    pthread_attr_init(&at); pthread_attr_setstacksize(&at, 192 * 1024);
    int rc = pthread_create(&th, &at, stop_thread, b);
    pthread_attr_destroy(&at);
    if (rc) {
        pstop_res_t r = { .err = "stop_failed" };
        registry_life(tile, do_stop_end, &r);
        pthread_mutex_lock(&jmu); b->used = 0; pthread_mutex_unlock(&jmu);
        return -1;
    }
    pthread_detach(th);
    for (int t = 0;; t += 50) {
        pthread_mutex_lock(&jmu);
        int done = b->done == 2;
        if (done) { *res = b->res; b->used = 0; }
        else if (t >= wait_ms && !b->done) b->detached = 1;
        int left = b->detached;
        pthread_mutex_unlock(&jmu);
        if (done) return 1;
        if (left) return 0;
        usleep(50 * 1000);
    }
}

/* ---- process watcher ---- */
static void *watch_thread(void *arg) {
    volatile int *quit = arg;
    static int pids[256], stats[256];
    static char names[256][PLAT_COMM_MAX];
    long long last = 0;
    int busy = 0;
    while (!*quit) {
        long long now = health_now_ms();
        if (busy || now - last >= 3000 || registry_transitions()) {
            int n = plat_proc_stats(pids, names, stats, 256);
            last = now;
            busy = n >= 0 ? registry_procs(pids, names, stats, n, now) : 0;
        }
        usleep(1000 * 1000);
    }
    return NULL;
}

int life_start(volatile int *quit) {
    pthread_t th; pthread_attr_t at;
    pthread_attr_init(&at); pthread_attr_setstacksize(&at, 128 * 1024);
    int rc = pthread_create(&th, &at, watch_thread, (void *)quit);
    pthread_attr_destroy(&at);
    if (rc) return -1;
    pthread_detach(th);
    return 0;
}
