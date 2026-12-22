/* SPDX-License-Identifier: GPL-3.0-or-later */
/* HW probe round 2: decoders for the sce* sensor blocks (pure, host-tested), CPU load from idle threads, FPS from
   the display flip counter, live sampler (ring of samples, polled by /probe), CSV time series + recording.
   Methods documented in docs/HW-SOURCES.md (studied from ps-export-bridge and the projects it cites; our code). */
#ifndef PS5DASH_HW_LIVE_H
#define PS5DASH_HW_LIVE_H
#include "../core/http.h"
#include "../core/json.h"
#include <stddef.h>
#include <stdint.h>

/* ---- decoders ---- */
#define HW_TEMP_OK(t) ((t) > -100 && (t) < 200)
#define HW_FAN_SCALE 1024
double hw_fan_ratio(unsigned duty);                     /* 0..1, -1 = invalid (> 1024) */

#define HW_RAILS 8
#define HW_POWER_BYTES 0x70                             /* the kernel always writes 112 bytes */
extern const char *const hw_rail_names[HW_RAILS];
/* rails 0/1 are live; rails 2/3 are the highest values of rails 0/1 seen since boot (12.60 console: they stay put while
   the clocks and rail 0 fall, word 26 = rail 2 + rail 3), so they must never be added to the total: docs/HW-FINDINGS.md */
typedef struct {
    int valid[HW_RAILS]; uint32_t mw[HW_RAILS], mv[HW_RAILS], ma[HW_RAILS]; int rails;
    double total_w;                                     /* rail 0 + rail 1 */
    double peak_w;                                      /* rail 2 + rail 3, -1 = none */
    double die_c, peak_c;                               /* words 25 (m degC) / 27 (degC), -1000 = none */
} hw_power_t;
int hw_power_decode(const uint32_t *w, size_t nwords, hw_power_t *p);   /* rails valid (0 = nothing usable) */

#define HW_SOC_DOMAINS 26
#define HW_SOC_GPU 20
#define HW_SOC_MEM 23
#define HW_SOC_FABRIC 24
const char *hw_soc_domain_name(int d);                  /* "gpu"/"memory"/"fabric"/"" */
int hw_mhz_ok(long mhz);                                /* 1..10000 */

/* ---- ICC counters (u32 words of the reply). 0 ok, -1 = implausible ---- */
/* sceKernelIccGetPowerOperatingTime: {u32 0, u32 pad, u64 seconds} */
int hw_icc_optime(const uint32_t *w, size_t nwords, uint64_t *seconds);
/* sceKernelIccGetPowerNumberOfBootShutdown: {u32 0, u32 boots, u32 shutdowns} */
int hw_icc_boots(const uint32_t *w, size_t nwords, uint32_t *boots, uint32_t *shutdowns);
/* sceKernelIccGetCountTime: {boots, n1, 0, shutdowns, n2, 0, u64 on_s, u64 other_s}; n1/n2/other_s: probably rest mode */
typedef struct { uint32_t boots, shutdowns, rest_in, rest_out; uint64_t on_s, rest_s; } hw_icc_count_t;
int hw_icc_count(const uint32_t *w, size_t nwords, hw_icc_count_t *o);

/* ---- network: if_data as the PS5 kernel fills it: the counters sit 24 bytes after the SDK header's offsets
   (seen on 12.60: lo0 then has rx packets == tx packets). Unconfirmed for rx_bytes. ---- */
typedef struct { uint64_t rx_packets, rx_errors, tx_packets, tx_errors, collisions, rx_bytes, tx_bytes; } hw_ifcnt_t;
int hw_ifdata_decode(const void *raw, size_t n, hw_ifcnt_t *o);   /* 0 ok, needs 104 bytes */

/* share of the whole CPU (all lanes) in %, from run time used within a wall-clock window */
double hw_cpu_share(double run_s, double wall_s, int ncpu);        /* -1 = no figure */
int hw_proc_is_idle(const char *name);                             /* "idle", "SceIdleCpuRv" */
int hw_mount_useful(const char *on, const char *fs);               /* 0: nullfs/devfs/tmpfs/procfs, sandboxes */

/* sw version block (0x28 bytes: u32 size, then the version string at +8) */
void hw_swver_decode(const unsigned char *blk, size_t n, char *out, size_t cap);
void hw_fw_bcd(uint32_t fw, char *out, size_t cap);     /* 0x13600007 -> "13.60" */
int hw_title_id_ok(const char *s);                      /* 4 letters + 5 digits, e.g. PPSA01234 / CUSA12345 */
void hw_raw_mask(unsigned char *b, size_t n);           /* printable runs >= 5 -> '*' (raw dumps: no serials) */

/* ---- CPU load from idle threads (sceKernelGetCpuUsage + sceKernelGetThreadName) ---- */
#define HW_LANES 16
#define HW_MAXTHREADS 3072
typedef struct { uint32_t pid, tid; int64_t us, uus, ss, sus; } hw_thread_time_t;  /* 40 bytes */
int hw_idle_lane(const char *thread_name);              /* SceIdleCpuN -> N, SceIdleCpuRv -> 13, else -1 */
typedef struct {
    uint32_t tid[HW_LANES]; double last_idle[HW_LANES]; int have_last[HW_LANES]; double last_at;
    double load[HW_LANES]; int have[HW_LANES]; int lanes;
} hw_load_state_t;
typedef int (*hw_tname_fn)(void *ctx, uint32_t tid, char *name);   /* 0 ok, name >= 64 bytes */
/* one sample; at = monotonic seconds; returns lanes with a load figure (needs two samples) */
int hw_load_update(hw_load_state_t *s, const hw_thread_time_t *t, int n, double at, hw_tname_fn nm, void *ctx);
double hw_load_avg(const hw_load_state_t *s);            /* -1 if none */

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

/* ---- sensor ops (real: hw_sce2.c on PS5; mock in tests) ---- */
typedef struct {
    int (*cpu_temp)(int *c);
    int (*soc_temp)(int idx, int *c);
    int (*fan)(uint16_t *duty);
    int (*power)(uint32_t *w112);     /* buffer >= HW_POWER_BYTES */
    int (*soc_clock)(uint32_t *mhz);  /* >= 64 words */
    int (*core_clock)(int *mhz);      /* >= 32 ints */
    int (*cpu_usage)(hw_thread_time_t *t, int *n);
    hw_tname_fn thread_name;
    int (*flips)(uint64_t *count);    /* 0 ok; NULL/!=0 = no game */
} hw_sensor_ops_t;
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
