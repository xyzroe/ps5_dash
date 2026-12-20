/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Single instance (all our ELFs and versions). Each copy names its process ps5-dash.elf / ps5-dash-probe.elf.
   At start: other copies found by EXACT name get SIGCONT+SIGTERM (graceful quit, main.c handler), SIGKILL after 3 s;
   if <base> is busy the holder is identified (GET /api/v1/info on loopback, then the interface address; body with
   "ps5-dash" = ours) and asked to quit (POST /api/v1/shutdown). Waits up to 8 s for the port (SO_REUSEADDR). Only a
   holder that is not ours sends us to base+1..base+span; instance_reclaim_start() then moves back when it is free. */
#ifndef PS5DASH_INSTANCE_H
#define PS5DASH_INSTANCE_H
#include "http.h"
enum { WHO_UNKNOWN = 0, WHO_OURS, WHO_FOREIGN };
const char *instance_who_name(int who);
int instance_identify(int port, int rounds, int tmo_ms);
/* returns the listening fd (or -1); *port = bound port; *took_over = 1 if an older copy was asked to quit */
int instance_acquire(int base, int span, int *port, int *took_over);
/* background: every ~3 s tries to bind base; on success swaps srv's listening socket and calls on_moved(base) */
int instance_reclaim_start(int base, http_server_t *srv, void (*on_moved)(int port), volatile int *quit);
/* logs pid/ppid/stat/flag/threads/name of a peer; 1 if it is STOPPED (stat 4) */
int instance_log_peer(int pid, const char *when);
/* "" or why the base port could not be taken (shown in the fallback notification / notice) */
const char *instance_busy_reason(void);
/* the quit flag (SIGTERM / shutdown): the take-over loop gives up when a newer copy asks us to quit */
void instance_set_quit(volatile int *q);
#endif
