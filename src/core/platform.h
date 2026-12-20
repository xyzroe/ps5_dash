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
int plat_spike_lang(jbuf_t *j);              /* S7: console language via dlsym (optional) */
/* S6: action = "status" | "create" | "open" | "remove"; port = deeplink port */
int plat_spike_shortcut(const char *action, int port, jbuf_t *j);
/* ---- M2 discovery (level A / A') ---- */
#define PLAT_COMM_MAX 24
/* running process names (sysctl KERN_PROC); returns the count or -1 if not available (host) */
int plat_proclist(char (*names)[PLAT_COMM_MAX], int max);
/* level A': TCP ports in LISTEN of all processes via KERN_PROC_FILEDESC; count or -1. Slow/unsafe on some FW:
   call only behind the opt-in flag and through task_run_timeout. */
int plat_listen_ports(int *ports, int max);
/* ---- M2 home-screen shortcut (src/ps5/shortcut.c; host: platform_host.c records the calls) ---- */
const char *plat_app_root(void);             /* "/user/app" or ./run-data/user-app */
/* registers <app_root>/<titleid> with libSceAppInstUtil (resolved at run time, no NEEDED); 0 ok, *rc = SCE code */
int plat_appinst_install(const char *titleid, int *rc, char *err, size_t cap);
int plat_appinst_uninstall(const char *titleid, int *rc, char *err, size_t cap);
#endif
