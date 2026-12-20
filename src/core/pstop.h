/* SPDX-License-Identifier: GPL-3.0-or-later */
/* "Stop" of a payload tile (owner, ux3 addendum A). Payload Manager's Payload API has no stop (its UI route
   /process_kill is not part of the API), so ps5-dash ends the process itself: the running processes (sysctl
   KERN_PROC, the same source as discovery level A and instance.c) are matched against the signature's
   match.process pattern. Guards: only signatures of our base, the pattern must be anchored (^...), never ourselves,
   pid <= 1, system processes (names starting with Sce/sce, mini-syscore) or Payload Manager; more than PSTOP_MAX matches = refused. */
#ifndef PS5DASH_PSTOP_H
#define PS5DASH_PSTOP_H
#include "platform.h"

#define PSTOP_MAX 4

/* pids to stop (into out, up to PSTOP_MAX). Returns the count, 0 = nothing runs, -1 = refused (bad pattern,
   too many matches) */
int pstop_select(const char *pattern, const int *pids, char (*names)[PLAT_COMM_MAX], int n, int self, int *out);
/* SIGTERM, wait up to wait_ms for the processes to go, then SIGKILL the rest. Returns how many are gone */
int pstop_kill(const int *pids, int n, int wait_ms);
#endif
