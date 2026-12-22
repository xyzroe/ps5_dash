/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "pstop.h"
#include "health.h"
#include "log.h"
#include "minire.h"
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static int protected_name(const char *n) {
    static const char *const pre[] = { "sce", "mini-syscore", "ps5-dash", "pldmgr", "elfldr", "kstuff", "kernel" };
    for (size_t i = 0; i < sizeof pre / sizeof *pre; i++) if (!strncasecmp(n, pre[i], strlen(pre[i]))) return 1;
    return !strcmp(n, "init");
}

int pstop_allowed(const char *p) { return p && p[0] == '^' && strlen(p) >= 3 && !protected_name(p + 1); }

int pstop_select(const char *pattern, const int *pids, char (*names)[PLAT_COMM_MAX], int n, int self, int *out) {
    if (!pattern || pattern[0] != '^' || strlen(pattern) < 3) return -1;
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (pids[i] <= 1 || pids[i] == self || protected_name(names[i])) continue;
        if (!mre_match(pattern, names[i], strlen(names[i]))) continue;
        if (k == PSTOP_MAX) return -1;
        out[k++] = pids[i];
    }
    return k;
}

int pstop_live_pid(const char *pattern, const int *pids, char (*names)[PLAT_COMM_MAX], const int *stats, int n) {
    int best = 0;
    for (int i = 0; i < n; i++)
        if (stats[i] != 4 && stats[i] != 5 && pids[i] > best && mre_match(pattern, names[i], strlen(names[i]))) best = pids[i];
    return best;
}

/* ---- the stop itself ---- */
#define LIST_MAX 256
typedef struct { int n, pids[LIST_MAX], stats[LIST_MAX]; char names[LIST_MAX][PLAT_COMM_MAX]; } plist_t;

static int plist(plist_t *l) { return l->n = plat_proc_stats(l->pids, l->names, l->stats, LIST_MAX); }

/* state of a pid we signalled: 0 gone (or the pid now belongs to another program), 4 leftover, else running */
static int pid_state(const plist_t *l, const char *pattern, int pid) {
    for (int i = 0; i < l->n; i++)
        if (l->pids[i] == pid) return l->stats[i] == 5 || !mre_match(pattern, l->names[i], strlen(l->names[i])) ? 0 : l->stats[i];
    return 0;
}

static int grace_ms(void) {
    const char *e = getenv("PS5DASH_STOP_GRACE_MS");   /* host tests only */
    return e && atoi(e) > 0 ? atoi(e) : PSTOP_GRACE_MS;
}

/* waits until the pids are gone; *live / *hung: what is left */
static void wait_gone(plist_t *l, const char *pattern, const int *pids, int n, int limit, int *live, int *hung) {
    long long t0 = health_now_ms(), hung_t0 = 0;
    for (;;) {
        usleep(150 * 1000);
        long long now = health_now_ms();
        if (plist(l) >= 0) {
            *live = *hung = 0;
            for (int i = 0; i < n; i++) { int s = pid_state(l, pattern, pids[i]); if (s == 4) ++*hung; else if (s) ++*live; }
            if (!*live && !*hung) return;
            if (*live) hung_t0 = 0; else if (!hung_t0) hung_t0 = now;
            if (hung_t0 && now - hung_t0 >= PSTOP_HUNG_MS) return;
        }
        if (now - t0 >= limit) return;
    }
}

/* running matches of the list into sel; leftovers are counted in *hung. -1 = refused */
static int running(const plist_t *l, const char *pattern, int *sel, int *hung) {
    int pids[LIST_MAX];
    char names[LIST_MAX][PLAT_COMM_MAX];
    int k = 0;
    *hung = 0;
    for (int i = 0; i < l->n; i++) {
        if (l->stats[i] == 5) continue;
        if (l->stats[i] == 4) { *hung += mre_match(pattern, l->names[i], strlen(l->names[i])) != 0; continue; }
        pids[k] = l->pids[i]; memcpy(names[k++], l->names[i], PLAT_COMM_MAX);
    }
    return pstop_select(pattern, pids, names, k, getpid(), sel);
}

void pstop_run(const char *pattern, pstop_res_t *r) {
    long long t0 = health_now_ms();
    memset(r, 0, sizeof *r);
    plist_t *l = pstop_allowed(pattern) ? malloc(sizeof *l) : NULL;
    if (!l) { r->err = "stop_refused"; return; }
    if (plist(l) < 0) { r->err = "stop_unavailable"; free(l); return; }
    /* state 4 may also be a plain SIGSTOP: wake it, what stays in state 4 is a leftover */
    int woke = 0;
    for (int i = 0; i < l->n; i++)
        if (l->stats[i] == 4 && l->pids[i] > 1 && !protected_name(l->names[i]) && mre_match(pattern, l->names[i], strlen(l->names[i]))) { plat_kill(l->pids[i], SIGCONT); woke = 1; }
    if (woke) { usleep(300 * 1000); if (plist(l) < 0) l->n = 0; }
    for (int round = 0; round < 3; round++) {
        int sel[PSTOP_MAX], hung = 0, live = 0, k = running(l, pattern, sel, &hung);
        r->stuck = hung;
        if (k < 0) { r->err = "stop_refused"; break; }
        if (!k) break;
        r->matched += k;
        for (int i = 0; i < k; i++) {
            int rc = plat_kill(sel[i], SIGTERM);
            lg("lifecycle: SIGTERM to pid %d (%s) -> %d (errno %d)", sel[i], pattern, rc, rc ? errno : 0);
        }
        wait_gone(l, pattern, sel, k, grace_ms(), &live, &hung);
        if (live || hung) {
            for (int i = 0; i < k; i++) {
                int st = pid_state(l, pattern, sel[i]);
                if (!st) continue;
                int rc = plat_kill(sel[i], SIGKILL);
                r->killed++;
                lg("lifecycle: pid %d still there %lld ms after SIGTERM (state %d): SIGKILL -> %d", sel[i], health_now_ms() - t0, st, rc);
            }
            wait_gone(l, pattern, sel, k, PSTOP_KILL_MS, &live, &hung);
        }
        r->stopped += k - live;
        if (live) { r->err = "stop_failed"; break; }
        usleep(200 * 1000);                          /* a supervisor may start it again: look once more */
        if (plist(l) < 0) break;
        if (round == 2 && running(l, pattern, sel, &hung) > 0) r->err = "stop_failed";
        else r->stuck = hung;
    }
    r->ms = (int)(health_now_ms() - t0);
    free(l);
}
