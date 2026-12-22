/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Platform layer: everything that differs between the PS5 payload and the host build (tests, dev).
   Each spike writes ONE JSON value into j and returns 0 = PASS, 1 = FAIL, 2 = SKIP (not available). */
#ifndef PS5DASH_PLATFORM_H
#define PS5DASH_PLATFORM_H
#include "json.h"
#include <stddef.h>

enum { SPIKE_PASS = 0, SPIKE_FAIL = 1, SPIKE_SKIP = 2 };

const char *plat_name(void);                 /* "ps5" or "host" */
const char *plat_data_dir(void);             /* /data/ps5-dash or ./run-data */
void plat_notify(const char *msg);           /* PS5 toast; host: log only */
void plat_sysinfo(jbuf_t *j);                /* object: fw, sdk, pid, ... (best effort) */

int plat_spike_proclist(jbuf_t *j);          /* S1: sysctl KERN_PROC names */
int plat_spike_filedesc_sockets(jbuf_t *j);  /* S2a: KERN_PROC_FILEDESC socket entries per pid */
int plat_spike_pcblist(jbuf_t *j);           /* S2b: net.inet.tcp.pcblist LISTEN ports */
/* S6: action = "status" | "create" | "open" | "remove"; port = deeplink port */
int plat_spike_shortcut(const char *action, int port, jbuf_t *j);
/* ---- M2 discovery (level A; A' rejected: S2 FAIL on 12.60) ---- */
#define PLAT_COMM_MAX 24
/* running process names (sysctl KERN_PROC); returns the count or -1 if not available (host) */
int plat_proclist(char (*names)[PLAT_COMM_MAX], int max);
/* ---- M2 home-screen shortcut (src/ps5/shortcut.c; host: platform_host.c records the calls) ---- */
const char *plat_app_root(void);             /* "/user/app" or ./run-data/user-app */
/* registers <app_root>/<titleid> with libSceAppInstUtil (resolved at run time, no NEEDED); 0 ok, *rc = SCE code */
int plat_appinst_install(const char *titleid, int *rc, char *err, size_t cap);
int plat_appinst_uninstall(const char *titleid, int *rc, char *err, size_t cap);
/* ---- single instance (instance.c) ---- */
/* sets the process name shown in the process list (PS5: SYS_thr_set_name; host: no-op) */
void plat_set_process_name(const char *name);
/* pids of OTHER running processes named exactly ps5-dash.elf / ps5-dash-probe.elf (any version); count or -1 */
int plat_peer_pids(int *pids, int max);
/* one process: parent pid, kinfo ki_stat (1 idle 2 run 3 sleep 4 STOP 5 zombie), ki_flag, thread count, name;
   0 ok, -1 gone/unknown. Stat 4 includes P_STOPPED_SINGLE: a process inside exit()/core dump waiting for a thread */
int plat_proc_info(int pid, int *ppid, int *stat, long *flag, int *nthreads, char *name, size_t cap);
/* running processes (pid + name, sysctl KERN_PROC; zombies skipped): count or -1 if not available.
   Host: only the test list PS5DASH_TEST_PROCS="<pid>:<name>,..." or the file PS5DASH_TEST_PROCS_FILE (read on every
   call; "<pid>:<name>[:<stat>]" per line, stat overrides the real state) */
int plat_proc_pids(int *pids, char (*names)[PLAT_COMM_MAX], int max);
/* the same with ki_stat of every process (4 = STOP, see above) */
int plat_proc_stats(int *pids, char (*names)[PLAT_COMM_MAX], int *stats, int max);
/* signal a process (PS5: kill resolved at run time from libkernel); 0 ok */
int plat_kill(int pid, int sig);
#endif
