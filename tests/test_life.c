/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Lifecycle: health phases in virtual time (slow starts 5/20/45 s, timeout reasons, stop, refresh) and the stop
   sequence against real child processes (PS5DASH_TEST_PROCS_FILE). */
#include "../src/core/health.h"
#include "../src/core/life.h"
#include "../src/core/pstop.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); fails++; } } while (0)
#define VIEW(h, s) (!strcmp(health_view(&(h)), s))

static health_t offline(void) { health_t h; memset(&h, 0, sizeof h); h.state = HS_OFFLINE; h.rtt_ms = -1; h.next_ms = 30000; return h; }

/* runs the checks from launch at t=0 until the service answers at up_ms; returns when the tile turned online, -1 never.
   from/to: the process is in the list in that window (from < 0: no process pattern) */
static long long start(health_t *h, long long up_ms, long long from, long long to, long long until) {
    if (from >= 0) health_proc(h, 0, 0);
    health_launch(h, 0, 0);
    health_launch_ack(h, 0);
    for (long long t = 0; t <= until; t += 100) {
        if (from >= 0 && t % 1000 == 0) health_proc(h, t >= from && t < to ? 77 : 0, t);
        if (h->next_ms > t) continue;
        int ok = t >= up_ms;
        health_step(h, ok, ok ? 2 : -1, ok ? 200 : -1, t, 5);
        if (h->state == HS_ONLINE) return t;
        if (t < 60000 && h->phase == HP_STARTING) CHECK(h->next_ms <= t + 1000);
    }
    return -1;
}

static void t_start(void) {
    static const long long d[] = { 0, 5000, 20000, 45000, 59000 };
    for (int i = 0; i < 5; i++) {
        health_t h = offline();
        long long on = start(&h, d[i], 1000, 1 << 30, 120000);
        CHECK(on >= d[i] && on <= d[i] + 1000 && VIEW(h, "online") && h.phase == HP_NONE);
    }
    health_t h = offline();
    CHECK(start(&h, 1 << 30, 1000, 1 << 30, 61000) < 0 && VIEW(h, "failed") && !strcmp(h.reason, "no_answer"));
    h = offline();
    CHECK(start(&h, 1 << 30, 1 << 29, 1 << 30, 61000) < 0 && !strcmp(h.reason, "no_process"));
    h = offline();
    CHECK(start(&h, 1 << 30, -1, 0, 61000) < 0 && VIEW(h, "failed") && !strcmp(h.reason, "timeout"));
    h = offline();
    CHECK(start(&h, 1 << 30, 1000, 4000, 15000) < 0 && VIEW(h, "failed") && !strcmp(h.reason, "exited"));   /* long before 60 s */
    /* slower than the limit: failed first, but still found online later, within the normal interval */
    h = offline();
    long long on = start(&h, 80000, 1000, 1 << 30, 120000);
    CHECK(on >= 80000 && on <= 85000 && VIEW(h, "online") && !h.reason[0]);
    /* Payload Manager refused */
    h = offline(); health_launch(&h, 0, 0); health_launch_fail(&h, "launch_failed", 10);
    CHECK(VIEW(h, "failed") && !strcmp(h.reason, "launch_failed"));
    /* a refresh during the start changes nothing, a refresh of a failed tile makes it plain offline */
    h = offline(); health_launch(&h, 0, 0); h.force = 1; health_step(&h, 0, -1, -1, 100, 5);
    CHECK(VIEW(h, "starting"));
    health_launch_fail(&h, "timeout", 200); h.force = 1; health_step(&h, 0, -1, -1, 300, 5);
    CHECK(VIEW(h, "offline"));
}

static void t_external(void) {
    health_t h = offline();
    health_proc(&h, 40, 0); CHECK(VIEW(h, "offline"));            /* first look: it was there before */
    health_proc(&h, 0, 1000); CHECK(VIEW(h, "offline"));
    health_proc(&h, 55, 2000); CHECK(VIEW(h, "starting") && h.next_ms == 0);
    for (long long t = 2000; t < 70000; t += 1000) health_step(&h, 0, -1, -1, t, 5);
    CHECK(VIEW(h, "offline"));                                    /* not launched by us: never "failed" */
    health_t o = offline(); health_step(&o, 1, 1, 200, 0, 5);
    health_proc(&o, 0, 0); health_proc(&o, 9, 1000); CHECK(VIEW(o, "online"));
}

static void t_stop(void) {
    health_t h = offline(); health_step(&h, 1, 1, 200, 0, 5);
    health_stop_begin(&h, 1000); CHECK(VIEW(h, "stopping"));
    health_step(&h, 1, 1, 200, 1500, 5); CHECK(VIEW(h, "stopping") && h.next_ms == 2500);   /* still closing */
    CHECK(health_step(&h, 0, -1, -1, 2500, 5) && VIEW(h, "offline"));                       /* first refusal is enough */
    health_stop_end(&h, 1, 0, 2600); CHECK(VIEW(h, "offline"));
    /* a leftover socket accepts silently (status 0): not online, neither after the stop nor while starting again */
    CHECK(!health_step(&h, 1, 1, 0, 3600, 5) && VIEW(h, "offline"));
    health_launch(&h, 4000, 0); health_step(&h, 1, 1, 0, 4000, 5); CHECK(VIEW(h, "starting"));
    health_t b = h; health_step(&b, 1, 1, 0, 64000, 5); CHECK(VIEW(b, "failed") && !strcmp(b.reason, "port_busy"));
    health_step(&h, 1, 1, 200, 5000, 5); CHECK(VIEW(h, "online"));
    /* failed stop: back to online */
    health_stop_begin(&h, 6000); health_stop_end(&h, 0, 0, 7000); CHECK(VIEW(h, "online"));
    /* refresh: no hysteresis; without it one miss is retried */
    health_t f = h; f.force = 1; health_step(&f, 0, -1, -1, 8000, 5); CHECK(VIEW(f, "offline"));
    health_step(&h, 0, -1, -1, 8000, 5); CHECK(VIEW(h, "online"));
}

/* ---- pstop_run with real processes ---- */
static char g_file[64];
/* a grandchild: launchd/init reaps it, so a killed one does not stay as a zombie of this test */
static int child(int ignore_term) {
    int p[2], pid = -1;
    if (pipe(p)) return -1;
    int mid = fork();
    if (!mid) {
        if (fork()) _exit(0);
        if (ignore_term) signal(SIGTERM, SIG_IGN);
        int me = (int)getpid();
        if (write(p[1], &me, sizeof me) != sizeof me) _exit(1);
        for (;;) pause();
    }
    waitpid(mid, NULL, 0);
    if (read(p[0], &pid, sizeof pid) != sizeof pid) pid = -1;
    close(p[0]); close(p[1]);
    return pid;
}
static void procs(const char *txt) { FILE *f = fopen(g_file, "w"); fputs(txt, f); fclose(f); }

static void t_pstop(void) {
    snprintf(g_file, sizeof g_file, "/tmp/ps5dash-life-%d", (int)getpid());
    setenv("PS5DASH_TEST_PROCS_FILE", g_file, 1); setenv("PS5DASH_STOP_GRACE_MS", "800", 1);
    char t[256]; pstop_res_t r;
    CHECK(pstop_allowed("^transmission") && pstop_allowed("^homescreenmanager"));
    CHECK(!pstop_allowed("^pldmgr") && !pstop_allowed("^SceShell") && !pstop_allowed("^elfldr") && !pstop_allowed("^PS5-dash") && !pstop_allowed("x") && !pstop_allowed(NULL));
    int a = child(0), b = child(0), g = child(0);
    snprintf(t, sizeof t, "%d:Transmission.elf\n%d:transmission_d.elf\n%d:SceShellCore\n", a, b, g); procs(t);
    pstop_run("^transmission", &r);
    CHECK(!r.err && r.matched == 2 && r.stopped == 2 && !r.killed && !r.stuck && r.ms < 1500);
    CHECK(kill(a, 0) && kill(b, 0) && !kill(g, 0));
    pstop_run("^transmission", &r); CHECK(!r.err && !r.matched);          /* idempotent */
    pstop_run("^sceshell", &r); CHECK(r.err && !strcmp(r.err, "stop_refused") && !kill(g, 0));
    /* ignores SIGTERM: SIGKILL after the grace time */
    a = child(1); snprintf(t, sizeof t, "%d:svc.elf\n", a); procs(t);
    pstop_run("^svc", &r); CHECK(!r.err && r.stopped == 1 && r.killed == 1 && kill(a, 0));
    /* suspended (SIGSTOP): woken up, then stopped */
    a = child(0); kill(a, SIGSTOP); snprintf(t, sizeof t, "%d:svc.elf\n", a); procs(t); usleep(100000);
    pstop_run("^svc", &r); CHECK(!r.err && r.stopped == 1 && !r.stuck && kill(a, 0));
    /* leftovers in state 4 (stuck in exit): six of them neither block nor count, the running one is stopped */
    a = child(0); snprintf(t, sizeof t, "%d:svc.elf:4\n%d:svc.elf:4\n%d:svc.elf:4\n%d:svc.elf:4\n%d:svc.elf:4\n%d:svc.elf:4\n%d:svc.elf\n", g, g, g, g, g, g, a); procs(t);
    /* the guard child stands in for the leftovers: it must survive SIGCONT */
    pstop_run("^svc", &r); CHECK(!r.err && r.matched == 1 && r.stopped == 1 && r.stuck == 6 && kill(a, 0) && !kill(g, 0));
    pstop_run("^svc", &r); CHECK(!r.err && r.matched == 0 && r.stuck == 6);
    unlink(g_file); pstop_run("^svc", &r); CHECK(r.err && !strcmp(r.err, "stop_unavailable"));
    kill(g, SIGKILL);
}

int main(void) {
    t_start(); t_external(); t_stop(); t_pstop();
    printf(fails ? "test_life: %d FAILED\n" : "test_life: OK\n", fails);
    return fails != 0;
}
