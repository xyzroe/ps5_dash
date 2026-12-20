/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host platform layer: lets the server and the probe page run on a dev machine. Console-only spikes report SKIP. */
#include "platform.h"
#include "log.h"
#include <stdio.h>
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
int plat_spike_lang(jbuf_t *j) { return skip(j); }
int plat_spike_shortcut(const char *action, int port, jbuf_t *j) {
    (void)port;
    jb_obj_begin(j); jb_kv_str(j, "action", action); jb_kv_str(j, "note", "console only"); jb_obj_end(j);
    return SPIKE_SKIP;
}

/* ---- M2 ---- */
int plat_proclist(char (*names)[PLAT_COMM_MAX], int max) { (void)names; (void)max; return -1; }
int plat_listen_ports(int *ports, int max) { (void)ports; (void)max; return -1; }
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
