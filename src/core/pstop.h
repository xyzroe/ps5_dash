/* SPDX-License-Identifier: GPL-3.0-or-later */
/* "Stop" of a payload tile. Payload Manager's Payload API has no stop ("Payload Manager never stops running
   payloads"; its UI route /process_kill gives a process 1.5 s and counts a sent SIGKILL as success), so ps5-dash ends
   the process itself: the running processes (sysctl KERN_PROC) are matched against the signature's match.process.
   Guards: only signatures of our base, the pattern must be anchored (^...), never ourselves, pid <= 1, system
   processes, the ELF loader or Payload Manager; more than PSTOP_MAX running matches = refused.
   12.60: a process stuck in exit() stays in the list in state 4 (STOP) and kill(pid, 0) still succeeds. Such leftovers
   are not running: they are neither targets nor a failure, only reported (stuck). */
#ifndef PS5DASH_PSTOP_H
#define PS5DASH_PSTOP_H
#include "platform.h"

#define PSTOP_MAX        4
#define PSTOP_GRACE_MS   10000   /* after SIGTERM: Transmission saves its state for several seconds */
#define PSTOP_KILL_MS    3000    /* after SIGKILL */
#define PSTOP_HUNG_MS    2500    /* only state-4 leftovers for this long: no point in waiting further */

typedef struct {
    int matched, stopped, killed, stuck, ms;   /* killed: needed SIGKILL; stuck: state-4 leftovers */
    const char *err;                           /* NULL, or stop_unavailable | stop_refused | stop_failed */
} pstop_res_t;

/* 1 if a process of this pattern may be stopped at all */
int pstop_allowed(const char *pattern);
/* pids to stop (into out, up to PSTOP_MAX). Returns the count, 0 = nothing runs, -1 = refused (bad pattern,
   too many matches) */
int pstop_select(const char *pattern, const int *pids, char (*names)[PLAT_COMM_MAX], int n, int self, int *out);
/* newest running (not state 4/5) process matching the pattern, 0 = none */
int pstop_live_pid(const char *pattern, const int *pids, char (*names)[PLAT_COMM_MAX], const int *stats, int n);
/* SIGTERM, wait, SIGKILL, check the process list, once more if something restarted it. Blocks up to ~40 s.
   matched == 0 and no err: nothing was running (already stopped) */
void pstop_run(const char *pattern, pstop_res_t *res);
#endif
