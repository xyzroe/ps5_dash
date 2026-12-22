/* SPDX-License-Identifier: GPL-3.0-or-later */
/* HW probe round 2: decoders for the sce* sensor blocks (pure, host-tested), CPU load from idle threads, FPS from
   the display flip counter, live sampler (ring of samples, polled by /probe), CSV time series + recording.
   Methods documented in docs/HW-SOURCES.md (studied from ps-export-bridge and the projects it cites; our code). */
#ifndef PS5DASH_HW_LIVE_H
#define PS5DASH_HW_LIVE_H
#include "../core/http.h"
#include "../core/hwdec.h"
#include "../core/json.h"
#include <stddef.h>
#include <stdint.h>

/* ---- network: if_data as the PS5 kernel fills it: the counters sit 24 bytes after the SDK header's offsets
   (seen on 12.60: lo0 then has rx packets == tx packets). Unconfirmed for rx_bytes. ---- */
typedef struct { uint64_t rx_packets, rx_errors, tx_packets, tx_errors, collisions, rx_bytes, tx_bytes; } hw_ifcnt_t;
int hw_ifdata_decode(const void *raw, size_t n, hw_ifcnt_t *o);   /* 0 ok, needs 104 bytes */

int hw_mount_useful(const char *on, const char *fs);               /* 0: nullfs/devfs/tmpfs/procfs, sandboxes */

/* sw version block (0x28 bytes: u32 size, then the version string at +8) */
void hw_swver_decode(const unsigned char *blk, size_t n, char *out, size_t cap);
void hw_raw_mask(unsigned char *b, size_t n);           /* printable runs >= 5 -> '*' (raw dumps: no serials) */

/* ---- FPS (flip counter) ---- */
#define HW_FPS_MAX 240.0
double hw_fps_calc(uint64_t prev, double prev_at, uint64_t cur, double at);   /* -1 = no figure */

/* ---- live samples / series ---- */
typedef struct {
    double t;                         /* unix seconds */
    int cpu_c, soc_c[16];             /* -1000 = none */
    double fan, power_w, gpu_w, load, fps;   /* -1 = none */
    int gpu_mhz, cpu_mhz;             /* 0 = none */
    double core[HW_LANES];            /* -1 = none */
} hw_sample_t;
void hw_sample_clear(hw_sample_t *s);
#define HW_RING 600                   /* 20 min at 2 s */
void hw_ring_push(const hw_sample_t *s);
int hw_ring_get(int idx_from_oldest, hw_sample_t *out);   /* 0 ok */
int hw_ring_count(void);
unsigned long hw_ring_seq(void);      /* total pushed */
size_t hw_csv_header(char *out, size_t cap);
size_t hw_csv_row(const hw_sample_t *s, char *out, size_t cap);
void hw_sample_json(jbuf_t *j, const hw_sample_t *s);

/* ---- sensor ops: hw_sensors_real (hwdec.h) + the FPS counter ---- */
extern const hw_sensor_ops_t *hw_sensor_ops;           /* set by hw_sce2.c, overridable by tests */
/* one sample through the ops, every call wrapped in hw_call_begin("live:<fn>") */
void hw_live_sample(hw_sample_t *out, hw_load_state_t *ls, uint64_t *flip_prev, double *flip_at);

/* ---- live control ---- */
void hw_live_init(void);
int hw_live_set(int on, int minutes);                   /* on: sample every 2 s for `minutes` (cap 60) */
int hw_record_start(int minutes);                       /* append to probe-hw/series.csv; 0 ok */
void hw_live_status_json(jbuf_t *j);
void hw_h_live(http_conn_t *c, const http_req_t *r);    /* GET  /probe/hw/api/live?since=N */
void hw_h_live_ctl(http_conn_t *c, const http_req_t *r);/* POST /probe/hw/api/live?on=1&min=10 | record=N */
void hw_h_series_csv(http_conn_t *c, const http_req_t *r); /* GET /probe/hw/series.csv[?file=1] */
#endif
