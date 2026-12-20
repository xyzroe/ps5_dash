/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "pstop.h"
#include "minire.h"
#include <errno.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

static int protected_name(const char *n) {
    return !strncmp(n, "Sce", 3) || !strncmp(n, "sce", 3) || !strncmp(n, "mini-syscore", 12) ||
           !strncmp(n, "ps5-dash", 8) || !strncmp(n, "pldmgr", 6) || !strncmp(n, "kernel", 6) || !strcmp(n, "init");
}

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

static int gone(int pid) { return plat_kill(pid, 0) != 0 && errno == ESRCH; }

int pstop_kill(const int *pids, int n, int wait_ms) {
    for (int i = 0; i < n; i++) plat_kill(pids[i], SIGTERM);
    int left = n;
    for (int t = 0; t < wait_ms && left; t += 50) {
        usleep(50 * 1000);
        left = 0;
        for (int i = 0; i < n; i++) left += !gone(pids[i]);
    }
    for (int i = 0; i < n && left; i++) if (!gone(pids[i])) plat_kill(pids[i], SIGKILL);
    usleep(100 * 1000);
    int done = 0;
    for (int i = 0; i < n; i++) done += gone(pids[i]);
    return done;
}
