/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Hardware sensors shared by ps5-dash (hwstat.c) and the probe: decoders of the sce* sensor blocks, CPU load from the
   idle threads, sensor function table. Pure, host-tested. Methods: docs/HW-SOURCES.md, meaning: docs/HW-FINDINGS.md. */
#ifndef PS5DASH_HWDEC_H
#define PS5DASH_HWDEC_H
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

/* share of the whole CPU (all lanes) in %, from run time used within a wall-clock window */
double hw_cpu_share(double run_s, double wall_s, int ncpu);        /* -1 = no figure */
int hw_proc_is_idle(const char *name);                             /* "idle", "SceIdleCpuRv" */
void hw_fw_bcd(uint32_t fw, char *out, size_t cap);     /* 0x13600007 -> "13.60" */
int hw_title_id_ok(const char *s);                      /* 4 letters + 5 digits, e.g. PPSA01234 / CUSA12345 */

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

/* ---- sensor ops. hw_sensors_real: src/ps5/hwstat_ps5.c on the console, hwstat_host.c (mock) on the host.
   Return 0 ok, HW_RC_MISSING = no such function in this firmware, anything else = error code ---- */
#define HW_RC_MISSING (-2)
typedef struct {
    int (*cpu_temp)(int *c);
    int (*soc_temp)(int idx, int *c);
    int (*fan)(uint16_t *duty);
    int (*power)(uint32_t *w112);     /* buffer >= HW_POWER_BYTES */
    int (*soc_clock)(uint32_t *mhz);  /* >= 64 words */
    int (*core_clock)(int *mhz);      /* >= 32 ints */
    int (*cpu_usage)(hw_thread_time_t *t, int *n);
    hw_tname_fn thread_name;
    int (*flips)(uint64_t *count);    /* 0 ok; NULL/!=0 = no game. Probe only: NULL in hw_sensors_real */
} hw_sensor_ops_t;
extern const hw_sensor_ops_t hw_sensors_real;

/* sysctl by name via {0,3} (src/core/hwsysctl.c); 0 ok */
int hw_sysctlbyname(const char *name, void *old, size_t *oldlen);
int hw_sysctl_num(const char *name, long long *v);   /* int/long/u64 by size */
#endif
