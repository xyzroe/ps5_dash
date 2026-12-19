/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host platform layer: lets the server and the probe page run on a dev machine. Console-only spikes report SKIP. */
#include "platform.h"
#include "log.h"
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
