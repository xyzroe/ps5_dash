/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host platform layer: lets the server and the probe page run on a dev machine. Console-only spikes report SKIP. */
#include "platform.h"
#include "log.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

const char *plat_name(void) { return "host"; }
const char *plat_data_dir(void) { return "run-data"; }
void plat_notify(const char *msg) { lg("notify: %s", msg); }
void plat_sysinfo(jbuf_t *j) { jb_obj_begin(j); jb_kv_int(j, "pid", getpid()); jb_obj_end(j); }

static int skip(jbuf_t *j) { jb_obj_begin(j); jb_kv_str(j, "note", "console only"); jb_obj_end(j); return SPIKE_SKIP; }
int plat_spike_proclist(jbuf_t *j) { return skip(j); }
int plat_spike_filedesc_sockets(jbuf_t *j) { return skip(j); }
int plat_spike_pcblist(jbuf_t *j) { return skip(j); }
int plat_spike_shortcut(const char *action, int port, jbuf_t *j) {
    (void)port;
    jb_obj_begin(j); jb_kv_str(j, "action", action); jb_kv_str(j, "note", "console only"); jb_obj_end(j);
    return SPIKE_SKIP;
}

/* ---- M2 ---- */
const char *plat_app_root(void) {
    const char *e = getenv("PS5DASH_APP_ROOT");
    return e && *e ? e : "run-data/user-app";
}
/* host: no AppInstUtil; counts the calls (tests read plat_host_appinst_calls) */
int plat_host_appinst_calls;
int plat_appinst_install(const char *titleid, int *rc, char *err, size_t cap) {
    plat_host_appinst_calls++;
    *rc = 0;
    lg("host: appinst install %s (simulated)", titleid);
    if (getenv("PS5DASH_APPINST_FAIL")) { *rc = (int)0x80990001u; snprintf(err, cap, "simulated failure"); return -1; }
    return 0;
}
int plat_appinst_uninstall(const char *titleid, int *rc, char *err, size_t cap) {
    plat_host_appinst_calls++;
    *rc = 0;
    lg("host: appinst uninstall %s (simulated)", titleid);
    return 0;
}

/* host: peers are found over HTTP only (tests run several copies on purpose), unless PS5DASH_HOST_PEERS=1
   (tests/instance.sh, value = absolute directory of the binaries): then processes started from that directory
   with basename ps5-dash / ps5-dash-probe count as peers (other checkouts running tests are never touched),
   like the exact process names on the console */
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>
void plat_set_process_name(const char *name) { (void)name; }
int plat_peer_pids(int *pids, int max) {
    const char *e = getenv("PS5DASH_HOST_PEERS");
    if (!e || e[0] != '/') return -1;
    size_t el = strlen(e);
    FILE *f = popen("ps -axo pid=,stat=,comm=", "r");
    if (!f) return -1;
    char line[512];
    int k = 0, self = getpid();
    while (k < max && fgets(line, sizeof line, f)) {
        int pid = 0; char st[16], comm[400];
        if (sscanf(line, "%d %15s %399[^\n]", &pid, st, comm) != 3 || pid == self || st[0] == 'Z') continue;
        const char *b = strrchr(comm, '/'); b = b ? b + 1 : comm;
        if (strncmp(comm, e, el) || comm[el] != '/' || strchr(comm + el + 1, '/')) continue;
        if (!strcmp(b, "ps5-dash") || !strcmp(b, "ps5-dash-probe")) pids[k++] = pid;
    }
    pclose(f);
    return k;
}
int plat_kill(int pid, int sig) { return kill(pid, sig); }
int plat_proc_stats(int *pids, char (*names)[PLAT_COMM_MAX], int *stats, int max) {
    const char *e = getenv("PS5DASH_TEST_PROCS"), *fn = getenv("PS5DASH_TEST_PROCS_FILE");
    char buf[2048] = "";
    if (fn && *fn) {
        FILE *f = fopen(fn, "r");
        if (!f) return -1;
        buf[fread(buf, 1, sizeof buf - 1, f)] = 0;
        fclose(f);
    } else if (e && *e) snprintf(buf, sizeof buf, "%s", e);
    else return -1;
    int k = 0;
    char *save = NULL;
    for (char *p = strtok_r(buf, ",\n", &save); p && k < max; p = strtok_r(NULL, ",\n", &save)) {
        int pid = 0, st = 0; char nm[PLAT_COMM_MAX];
        if (sscanf(p, "%d:%23[^:]:%d", &pid, nm, &st) < 2 || kill(pid, 0)) continue;   /* alive only */
        if (!st) {
            int pp, nt; long fl; char x[64];
            if (plat_proc_info(pid, &pp, &st, &fl, &nt, x, sizeof x)) continue;
        }
        if (st == 5) continue;
        pids[k] = pid; stats[k] = st; snprintf(names[k++], PLAT_COMM_MAX, "%s", nm);
    }
    return k;
}
int plat_proc_pids(int *pids, char (*names)[PLAT_COMM_MAX], int max) {
    int st[256];
    return plat_proc_stats(pids, names, st, max < 256 ? max : 256);
}
int plat_proc_info(int pid, int *ppid, int *stat, long *flag, int *nthreads, char *name, size_t cap) {
    char cmd[96], line[512], st[16], comm[400];
    snprintf(cmd, sizeof cmd, "ps -o ppid=,stat=,comm= -p %d 2>/dev/null", pid);
    FILE *f = popen(cmd, "r");
    if (!f) return -1;
    int ok = fgets(line, sizeof line, f) && sscanf(line, "%d %15s %399[^\n]", ppid, st, comm) == 3;
    pclose(f);
    if (!ok) return -1;
    /* ps letters -> kinfo ki_stat numbers */
    *stat = st[0] == 'T' ? 4 : st[0] == 'Z' ? 5 : st[0] == 'R' ? 2 : 3;
    *flag = 0; *nthreads = 0;
    const char *b = strrchr(comm, '/');
    snprintf(name, cap, "%s", b ? b + 1 : comm);
    return 0;
}

/* host: the scanner's process names come from PS5DASH_TEST_PROCS(_FILE) as well (recognition by evidence) */
int plat_proclist(char (*names)[PLAT_COMM_MAX], int max) {
    static int pids[256], stats[256];
    if (max > 256) max = 256;
    return plat_proc_stats(pids, names, stats, max);
}
