/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Level B (docs/archive/PLAN.md §3.3): which TCP ports are open on the console interface address (netif.h).
   Non-blocking connect() + poll, at most `conc` (<= SCAN_MAX_CONC) sockets at once, each bounded by timeout_ms;
   a connected socket is closed at once, nothing is sent. */
#ifndef PS5DASH_SCAN_H
#define PS5DASH_SCAN_H
#define SCAN_MAX_CONC     64
#define SCAN_QUICK_CONC   32
#define SCAN_FULL_CONC    64
#define SCAN_TIMEOUT_MS   250
typedef void (*scan_progress_fn)(int done, int total, int found, void *arg);
/* ports[n] are tried; open ones are written to open_out (up to max_open, ascending input order kept).
   Returns the number of open ports found (may exceed max_open: extra ones are counted, not stored), -1 on error.
   *cancel (may be NULL) stops early. progress (may be NULL) is called about every 512 ports and at the end.
   pause_every/pause_ms (0 = none): sleep pause_ms after every pause_every ports to limit the load (full scan). */
int scan_ports(const int *ports, int n, int conc, int timeout_ms, int *open_out, int max_open,
               volatile int *cancel, scan_progress_fn progress, void *arg, int pause_every, int pause_ms);
#endif
