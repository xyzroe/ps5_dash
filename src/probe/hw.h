/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Hardware/load diagnostics of the probe build (steps H1..H7 safe, X1..X2 experimental). Read-only: no writes to
   hardware, no state-changing ioctl. Each step runs in its own thread with a timeout; every risky call writes an
   "inflight" marker to disk (fsync) BEFORE it runs, so a crash names the call and the next start skips it. */
#ifndef PS5DASH_HW_H
#define PS5DASH_HW_H
#include "../core/http.h"
#include "../core/json.h"
#include <stddef.h>

/* ---- sysctl tree walk (mockable for host tests) ---- */
typedef struct {
    void *ctx;
    /* next OID after mib[0..n) ({0,2}); 0 ok, -1 end/error */
    int (*next)(void *ctx, const int *mib, size_t n, int *out, size_t *outn);
    int (*name)(void *ctx, const int *mib, size_t n, char *buf, size_t cap);              /* {0,1} */
    int (*fmt)(void *ctx, const int *mib, size_t n, unsigned *kind, char *fmt, size_t cap);/* {0,4} */
    /* value; *len in = buffer size, out = bytes; *full = size the kernel reports (may be > buffer); 0 ok else errno */
    int (*get)(void *ctx, const int *mib, size_t n, void *buf, size_t *len, size_t *full);
} hw_sysctl_ops_t;
extern const hw_sysctl_ops_t hw_sysctl_real;

typedef struct {
    const char *name; unsigned kind; const char *fmt;
    const void *val; size_t len, full; int err;    /* err: 0 ok, errno, or -1 = skipped by rule */
} hw_oid_t;
typedef int (*hw_oid_cb)(void *u, const hw_oid_t *o); /* return nonzero to stop */
typedef struct { int visited, read, skipped, errors, truncated, stopped; } hw_walk_stats_t;
#define HW_SYSCTL_VALMAX 4096
/* skip(name) != 0 -> value not read; max_oids/deadline_ms (monotonic, 0 = none) bound the walk;
   inflight(name) is called before each value read (crash marker) */
void hw_sysctl_walk(const hw_sysctl_ops_t *ops, int (*skip)(const char *name), void (*inflight)(const char *name),
                    int max_oids, long deadline_ms, hw_oid_cb cb, void *u, hw_walk_stats_t *st);
/* value as text: ints/strings/opaque hex (limited); returns out */
char *hw_sysctl_format(unsigned kind, const char *fmt, const void *val, size_t len, char *out, size_t cap);
const char *hw_sysctl_type_name(unsigned kind);
/* built-in skip rules (potentially blocking/huge/private) */
int hw_sysctl_skip_builtin(const char *name);

/* ---- privacy ---- */
int hw_name_sensitive(const char *name);  /* serial/psid/idps/mac/hostuuid/... -> 1 */
void hw_mask_text(char *s);               /* in place: MAC-like and IPv4-like tokens -> x */

/* ---- step results / store ---- */
enum { HW_PASS = 0, HW_FAIL = 1, HW_SKIP = 2, HW_TIMEOUT = 3, HW_ERROR = 4 };
void hw_init(const char *data_dir);
void hw_report_json(jbuf_t *j);           /* {"schema":1,"steps":{..},"skip":[..],"crashed_last":..,"sources":[..]} */
int hw_step_index(const char *id);        /* -1 unknown */
/* skip list: a call name that crashed last time; returns 1 if name must be skipped */
int hw_skipped(const char *call);
/* crash marker around one risky call: begin returns 0 = go, 1 = skip (in skip list) */
int hw_call_begin(const char *call);
void hw_call_end(void);
void hw_call_current(char *out, size_t cap);   /* call in flight ("" none) */
void hw_skip_add(const char *call);
const char *hw_dir(void);                 /* <data>/probe-hw */

/* ---- collectors (hw_sys.c, hw_sce.c, hw_nvme.c): one JSON value into j, return HW_* ---- */
int hw_step_sce_basic(jbuf_t *j);         /* H1 */
int hw_step_sysctl_dump(jbuf_t *j);       /* H2 */
int hw_step_cpu(jbuf_t *j);               /* H3 */
int hw_step_mem(jbuf_t *j);               /* H4 */
int hw_step_disks(jbuf_t *j);             /* H5 */
int hw_step_net(jbuf_t *j);               /* H6 */
int hw_step_sysctl_sensors(jbuf_t *j);    /* H7 */
int hw_step_sce_ext(jbuf_t *j);           /* X1 experimental */
int hw_step_nvme(jbuf_t *j);              /* X2 experimental */
int hw_step_temps(jbuf_t *j);             /* H8 .. H16, X3 .. X5: hw_sce2.c */
int hw_step_fan(jbuf_t *j);
int hw_step_power(jbuf_t *j);
int hw_step_clocks(jbuf_t *j);
int hw_step_cpuload(jbuf_t *j);
int hw_step_sysinfo(jbuf_t *j);
int hw_step_mem2(jbuf_t *j);
int hw_step_icc(jbuf_t *j);
int hw_step_procs2(jbuf_t *j);
int hw_step_fps(jbuf_t *j);
int hw_step_pagetables(jbuf_t *j);
int hw_step_extra(jbuf_t *j);
void hw_sce_mem(jbuf_t *j);               /* direct/flexible memory object (used by H4) */
/* sysctl by name via {0,3}; 0 ok */
int hw_sysctlbyname(const char *name, void *old, size_t *oldlen);
int hw_sysctl_num(const char *name, long long *v);   /* int/long/u64 by size */

/* ---- HTTP ---- */
void hw_h_page_js(http_conn_t *c, const http_req_t *r);   /* GET /probe/hw.js */
void hw_h_run(http_conn_t *c, const http_req_t *r);       /* POST /probe/hw/api/run?id=H1 */
void hw_h_state(http_conn_t *c, const http_req_t *r);     /* GET /probe/hw/api/state */
void hw_h_unskip(http_conn_t *c, const http_req_t *r);    /* POST /probe/hw/api/unskip */
void hw_h_sysctl_txt(http_conn_t *c, const http_req_t *r);/* GET /probe/hw/sysctl.txt */
#endif
