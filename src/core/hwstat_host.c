/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host mock of the hardware sensors (dev server, tests, probe on the host). Test switches, host only:
   PS5DASH_HW_MOCK="fan=fail,power=missing,soc_clock=hang,cpu_temp=slow,cpu_usage=crash,title=none"; PS5DASH_HW_COUNT=<file>: one byte per call. */
#ifndef __PROSPERO__
#include "hwstat.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* 0 = answer normally, else the return code of the call */
static int inject(const char *fn) {
    const char *cnt = getenv("PS5DASH_HW_COUNT"), *e = getenv("PS5DASH_HW_MOCK");
    if (cnt) { FILE *f = fopen(cnt, "a"); if (f) { fputc('.', f); fclose(f); } }
    size_t n = strlen(fn);
    for (const char *p = e; p && *p; p = strchr(p, ',') ? strchr(p, ',') + 1 : NULL) {
        if (strncmp(p, fn, n) || p[n] != '=') continue;
        const char *v = p + n + 1;
        if (!strncmp(v, "missing", 7)) return HW_RC_MISSING;
        if (!strncmp(v, "none", 4)) return -1;
        if (!strncmp(v, "crash", 5)) _exit(139);
        if (!strncmp(v, "slow", 4)) { sleep(3); return 0; }
        if (!strncmp(v, "hang", 4)) for (;;) sleep(1000);
        return (int)0x80020016u;
    }
    return 0;
}
#define INJ(fn) do { int rc_ = inject(fn); if (rc_) return rc_; } while (0)

/* ---- host mock sensors: plausible, slowly varying values (fixtures from upstream docs: GPU 900/2150 MHz,
   rail 0 1.4..96 W, rails 2/3 = highest rails 0/1 so far, duty 0..1024, idle threads SceIdleCpuN / SceIdleCpuRv) ---- */
static double ph(void) { return (double)time(NULL) / 20.0; }
static int m_cpu_temp(int *c) { INJ("cpu_temp"); *c = 50 + (int)(8 * sin(ph())); return 0; }
static int m_soc_temp(int i, int *c) { INJ("soc_temp"); *c = 45 + (i * 5) % 9 + (int)(3 * sin(ph() + i)); return 0; }
static int m_fan(uint16_t *d) { INJ("fan"); *d = (uint16_t)(400 + 200 * sin(ph())); return 0; }
static int m_power(uint32_t *w) {
    static const uint32_t base[12] = { 48000, 875, 54857, 9000, 1050, 8571, 61000, 950, 64211, 10500, 1050, 10000 };
    INJ("power");
    memset(w, 0, 128); memcpy(w, base, sizeof base);
    w[24] = 0x3a3c; w[25] = 55500; w[26] = 71500; w[27] = 60; return 0;
}
static int m_soc_clock(uint32_t *m) { INJ("soc_clock"); memset(m, 0, 256); m[0] = 1600; m[HW_SOC_GPU] = 2150; m[HW_SOC_MEM] = 1750; m[HW_SOC_FABRIC] = 1600; return 0; }
static int m_core_clock(int *m) { INJ("core_clock"); memset(m, 0, 128); for (int i = 0; i < 8; i++) m[i] = 3500; return 0; }
static int m_cpu_usage(hw_thread_time_t *t, int *n) {
    INJ("cpu_usage");
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    double now = ts.tv_sec + ts.tv_nsec / 1e9;
    for (int l = 0; l < HW_LANES; l++) {      /* idle share 0.3 + 0.04 * lane */
        double idle = now * (0.3 + 0.04 * l);
        memset(&t[l], 0, sizeof t[l]);
        t[l].pid = 0; t[l].tid = 100 + (uint32_t)l;
        t[l].ss = (int64_t)idle; t[l].sus = (int64_t)((idle - (double)(int64_t)idle) * 1e6);
    }
    t[HW_LANES].tid = 999; *n = HW_LANES + 1; return 0;
}
static int m_thread_name(void *x, uint32_t tid, char *nm) {
    (void)x;
    if (tid == 113) snprintf(nm, 64, "SceIdleCpuRv");
    else if (tid >= 100 && tid < 116) snprintf(nm, 64, "SceIdleCpu%u", tid - 100);
    else snprintf(nm, 64, "SceShellUI");
    return 0;
}
const hw_sensor_ops_t hw_sensors_real = { m_cpu_temp, m_soc_temp, m_fan, m_power, m_soc_clock, m_core_clock,
                                          m_cpu_usage, m_thread_name, NULL };

static double h_mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }
static double h_wall(void) { return (double)time(NULL); }
static int h_model(char *o) { INJ("model"); snprintf(o, 64, "CFI-1216A 01X"); return 0; }
static int h_fw(char *o, size_t cap) { hw_fw_bcd(0x12600001u, o, cap); return 0; }
static int h_uptime(double *s) { INJ("uptime"); *s = 18720; return 0; }
static int h_boots(uint32_t *w) { INJ("boots"); memset(w, 0, 64); w[1] = 500; w[2] = 499; return 0; }
static int h_optime(uint32_t *w) { INJ("optime"); memset(w, 0, 64); w[2] = 3600000; return 0; }
static int h_swap(double *t, double *a) { INJ("swap"); *t = 11055136768.0; *a = 10655136768.0; return 0; }
static int h_procs(hwstat_proc_t *v, int max, int *n) {
    INJ("procs");
    static const struct { const char *n; double load; double rss; } p[] = {   /* load in CPU lanes */
        { "idle", 11, 0 }, { "eboot.bin", 3.6, 6.1e9 }, { "SceShellUI", 0.45, 4e8 }, { "SceShellCore", 0.2, 2e8 },
        { "SceSysAvControl", 0.12, 5e7 }, { "SceRedisServer", 0.03, 3e7 }, { "ps5-dash.elf", 0.01, 9e6 } };
    int k = 0;
    for (; k < (int)(sizeof p / sizeof *p) && k < max; k++) {
        v[k].pid = 10 + k; snprintf(v[k].name, sizeof v[k].name, "%s", p[k].n);
        v[k].run_us = (uint64_t)(h_mono() * p[k].load * 1e6); v[k].rss = (uint64_t)p[k].rss;
    }
    *n = k; return 0;
}
static int h_title(int pid, char *t) { (void)pid; INJ("title"); strcpy(t, "PPSA01234"); return 0; }
static int h_disk(const char *path, const char *parent, double *total, double *avail) {
    (void)parent; INJ("disk");
    if (!strcmp(path, "/user")) { *total = 673.9e9; *avail = 263.8e9; return 0; }
    if (!strcmp(path, "/mnt/ext0")) { *total = 3.99e12; *avail = 0.31e12; return 0; }
    return 1;
}
const hwstat_ops_t hwstat_ops_real = { &hw_sensors_real, h_model, h_fw, h_uptime, h_boots, h_optime, h_swap, h_procs,
                                       h_title, h_disk, h_mono, h_wall };
#endif
