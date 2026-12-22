/* SPDX-License-Identifier: GPL-3.0-or-later */
/* "PS5 status": live hardware values by groups for GET /api/v1/hw and SSE `hw` (docs/HW-STATUS-SPEC.md).
   Sensors are read by one worker thread and only while somebody looks (an SSE stream with ?hw=1 or a GET within the
   last 10 s); otherwise both threads sleep. Read-only, no identifiers, no history. */
#ifndef PS5DASH_HWSTAT_H
#define PS5DASH_HWSTAT_H
#include "http.h"
#include "hwdec.h"
#include "json.h"

typedef struct { int pid; char name[24]; uint64_t run_us, rss; } hwstat_proc_t;
/* platform calls: 0 ok, HW_RC_MISSING, else error */
typedef struct {
    const hw_sensor_ops_t *s;
    int (*model)(char *out64);
    int (*fw)(char *out, size_t cap);
    int (*uptime)(double *s);
    int (*icc_boots)(uint32_t *w16);
    int (*icc_optime)(uint32_t *w16);
    int (*swap)(double *total, double *avail);          /* bytes */
    int (*procs)(hwstat_proc_t *v, int max, int *n);
    int (*title)(int pid, char *title10);               /* else: this process is not a running game */
    int (*disk)(const char *path, const char *parent, double *total, double *avail);   /* 1 = nothing mounted */
    double (*mono)(void), (*wall)(void);                /* seconds */
} hwstat_ops_t;
extern const hwstat_ops_t hwstat_ops_real;              /* src/ps5/hwstat_ps5.c; hwstat_host.c = mock */
extern const hwstat_ops_t *hwstat_ops;                  /* overridable by tests */

/* version: ps5-dash version, part of the key of the verified-calls list. Starts no thread, calls no sensor */
void hwstat_init(const char *data_dir, const char *version, volatile int *quit);
void hwstat_set_enabled(int on);                        /* settings.hw_enabled */
int hwstat_enabled(void);
void hwstat_touch(void);                                /* somebody looks: keep polling for the next 10 s */
char *hwstat_snapshot(void);                            /* full document, malloc'ed; NULL = out of memory */
void hwstat_crash_note(void);                           /* crash signal handler: remember the call in flight */
void hwstat_h_get(http_conn_t *c, const http_req_t *r);    /* GET  /api/v1/hw */
void hwstat_h_reset(http_conn_t *c, const http_req_t *r);  /* POST /api/v1/hw/reset */

/* free/total of a mounted volume; parent != NULL: same st_dev = nothing mounted there (1) */
int hwstat_statvfs(const char *path, const char *parent, double *total, double *avail);

/* ---- for tests: one poll without threads ---- */
void hwstat_poll_begin(void);                           /* a new watching period: volatile groups become pending */
void hwstat_poll(int n);                                /* tick n: 0 = everything, then by the schedule */
char *hwstat_changes(void);                             /* groups changed since the last call (SSE `hw`), malloc'ed */
#endif
