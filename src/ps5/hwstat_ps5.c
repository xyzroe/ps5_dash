/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Hardware sensor calls on the console (read-only). Every function is resolved at run time (ps5_dsym, no new imports)
   and writes into a mapping with a PROT_NONE guard page behind it. No identifiers are ever asked for (serial, PSID,
   IDPS, SoC id, MAC), no /dev nodes are opened. Methods, buffer sizes and units: docs/HW-SOURCES.md. */
#include "hwstat_ps5.h"
#include "../core/hwstat.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/user.h>
#include <ps5/kernel.h>

pthread_mutex_t hw_sens_mu = PTHREAD_MUTEX_INITIALIZER;

void *hw_ksym(const char *name) {
    static const char *libs[] = { "libkernel_sys.sprx", "libkernel.sprx", "libkernel_web.sprx", NULL };
    for (int i = 0; libs[i]; i++) { void *p = ps5_dsym(libs[i], name, 0); if (p) return p; }
    return NULL;
}
unsigned char *hw_gmap(int slot, size_t pages) {
    static unsigned char *m[8];
    if (slot < 0 || slot >= 8) return NULL;
    if (!m[slot]) {
        size_t sz = pages * HW_GUARD_BYTES;
        unsigned char *p = mmap(NULL, sz + HW_GUARD_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (p == MAP_FAILED) return NULL;
        if (mprotect(p + sz, HW_GUARD_BYTES, PROT_NONE)) { munmap(p, sz + HW_GUARD_BYTES); return NULL; }
        m[slot] = p;
    }
    return m[slot];
}
unsigned char *hw_tail(int slot, size_t pages, size_t bytes) {
    unsigned char *p = hw_gmap(slot, pages);
    return p ? p + pages * HW_GUARD_BYTES - bytes : NULL;
}
#define SYM(var, type, name) static __typeof__(type) var; if (!var) var = (type)hw_ksym(name); if (!var) return HW_RC_MISSING

static int r_cpu_temp(int *c) {
    SYM(f, int (*)(int *), "sceKernelGetCpuTemperature");
    int *o = (int *)hw_tail(0, 1, 64); if (!o) return -3;
    memset(o, 0, 64); *o = -1000; int rc = f(o); *c = *o; return rc;
}
static int r_soc_temp(int i, int *c) {
    SYM(f, int (*)(int, int *), "sceKernelGetSocSensorTemperature");
    int *o = (int *)hw_tail(0, 1, 64); if (!o) return -3;
    memset(o, 0, 64); *o = -1000; int rc = f(i, o); *c = *o; return rc;
}
static int r_fan(uint16_t *duty) {
    SYM(f, int (*)(uint16_t *, uint64_t *), "sceKernelGetCurrentFanDuty");
    unsigned char *a = hw_tail(1, 1, 64), *b = hw_tail(2, 1, 64); if (!a || !b) return -3;
    memset(a, 0xff, 64); memset(b, 0, 64);
    int rc = f((uint16_t *)a, (uint64_t *)b); memcpy(duty, a, 2); return rc;
}
static int r_power(uint32_t *w) {   /* the kernel writes 0x70 bytes; smaller buffers hung consoles (ps5upload) */
    SYM(f, int (*)(void *), "sceKernelGetSocPowerConsumption");
    unsigned char *o = hw_tail(1, 1, 256); if (!o) return -3;
    memset(o, 0, 256); int rc = f(o); memcpy(w, o, 128); return rc;
}
static int r_soc_clock(uint32_t *mhz) {
    SYM(f, int (*)(uint32_t *), "sceKernelGetSocClock");
    unsigned char *o = hw_tail(1, 1, 1024); if (!o) return -3;
    memset(o, 0, 1024); int rc = f((uint32_t *)o); memcpy(mhz, o, 256); return rc;
}
static int r_core_clock(int *mhz) {
    SYM(f, int (*)(int *), "sceKernelGetCpuCoreClock");
    unsigned char *o = hw_tail(1, 1, 1024); if (!o) return -3;
    memset(o, 0, 1024); int rc = f((int *)o); memcpy(mhz, o, 128); return rc;
}
/* 3072 entries x 40 bytes (the kernel listed 1438 threads to a caller that offered 64) */
static int r_cpu_usage(hw_thread_time_t *t, int *n) {
    SYM(f, int (*)(void *, int32_t *), "sceKernelGetCpuUsage");
    const size_t bytes = sizeof(hw_thread_time_t) * HW_MAXTHREADS;
    const size_t pages = (bytes + HW_GUARD_BYTES - 1) / HW_GUARD_BYTES;
    unsigned char *o = hw_tail(3, pages, bytes); int32_t *cnt = (int32_t *)hw_tail(2, 1, 64);
    if (!o || !cnt) return -3;
    *cnt = HW_MAXTHREADS;
    int rc = f(o, cnt);
    int k = *cnt; if (k < 0) k = 0; if (k > HW_MAXTHREADS) k = HW_MAXTHREADS;
    memcpy(t, o, (size_t)k * sizeof *t); *n = *cnt; return rc;
}
static int r_thread_name(void *ctx, uint32_t tid, char *name) {
    (void)ctx;
    SYM(f, int (*)(uint32_t, char *), "sceKernelGetThreadName");
    unsigned char *o = hw_tail(4, 1, 256); if (!o) return -3;
    memset(o, 0, 256); int rc = f(tid, (char *)o); memcpy(name, o, 63); name[63] = 0; return rc;
}
#define LOCKED(call) { pthread_mutex_lock(&hw_sens_mu); int rc_ = call; pthread_mutex_unlock(&hw_sens_mu); return rc_; }
static int l_cpu_temp(int *c) LOCKED(r_cpu_temp(c))
static int l_soc_temp(int i, int *c) LOCKED(r_soc_temp(i, c))
static int l_fan(uint16_t *d) LOCKED(r_fan(d))
static int l_power(uint32_t *w) LOCKED(r_power(w))
static int l_soc_clock(uint32_t *m) LOCKED(r_soc_clock(m))
static int l_core_clock(int *m) LOCKED(r_core_clock(m))
static int l_cpu_usage(hw_thread_time_t *t, int *n) LOCKED(r_cpu_usage(t, n))
static int l_thread_name(void *x, uint32_t tid, char *nm) LOCKED(r_thread_name(x, tid, nm))
const hw_sensor_ops_t hw_sensors_real = { l_cpu_temp, l_soc_temp, l_fan, l_power, l_soc_clock, l_core_clock,
                                          l_cpu_usage, l_thread_name, NULL };

/* ---- processes ---- */
unsigned char *hw_procs_buf(size_t *len) {
    int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC };
    static unsigned char b[512 * 1024];
    size_t sz = sizeof b;
    int rc = sysctl(mib, 3, b, &sz, NULL, 0);   /* ENOMEM still yields whole records */
    if ((rc && !sz) || sz < sizeof(struct kinfo_proc)) return NULL;
    size_t st = (size_t)((struct kinfo_proc *)b)->ki_structsize;
    if (st < offsetof(struct kinfo_proc, ki_comm) + COMMLEN + 1 || st > sz) return NULL;
    *len = sz; return b;
}
int hw_app_title(int pid, char title[10]) {
    SYM(f, int (*)(int, void *), "sceKernelGetAppInfo");
    unsigned char *o = hw_tail(6, 1, 256); if (!o) return -3;
    memset(o, 0, 256);
    int rc = f(pid, o);
    if (rc) return rc == HW_RC_MISSING ? -1 : rc;
    memcpy(title, o + 0x10, 9); title[9] = 0;
    return hw_title_id_ok(title) ? 0 : -1;
}

/* ---- the rest of the status page (hwstat.h) ---- */
static int r_model(char *out) {
    SYM(f, int (*)(char *), "sceKernelGetHwModelName");
    char *o = (char *)hw_tail(5, 1, 1024); if (!o) return -3;
    memset(o, 0, 1024); int rc = f(o); memcpy(out, o, 63); out[63] = 0; return rc;
}
static int r_icc(int which, uint32_t *w) {
    unsigned char *o = hw_tail(5, 1, 128); if (!o) return -3;
    memset(o, 0, 128);
    int rc;
    if (which) { SYM(f, int (*)(void *), "sceKernelIccGetPowerOperatingTime"); rc = f(o); }
    else { SYM(f, int (*)(void *), "sceKernelIccGetPowerNumberOfBootShutdown"); rc = f(o); }
    memcpy(w, o, 64); return rc;
}
static int l_model(char *o) LOCKED(r_model(o))
static int l_boots(uint32_t *w) LOCKED(r_icc(0, w))
static int l_optime(uint32_t *w) LOCKED(r_icc(1, w))
static int l_title(int pid, char *t) LOCKED(hw_app_title(pid, t))
static int p_fw(char *out, size_t cap) { hw_fw_bcd(kernel_get_fw_version(), out, cap); return out[0] ? 0 : -1; }
static int p_uptime(double *s) {
    struct timeval bt; size_t l = sizeof bt;
    if (hw_sysctlbyname("kern.boottime", &bt, &l) || bt.tv_sec <= 0) return -1;
    *s = (double)time(NULL) - (double)bt.tv_sec; return 0;
}
static int p_swap(double *total, double *avail) {   /* vm.swap_total in bytes, vm.swap_avail in 16 KB pages */
    long long t, a;
    if (hw_sysctl_num("vm.swap_total", &t) || hw_sysctl_num("vm.swap_avail", &a)) return -1;
    *total = (double)t; *avail = (double)a * 16384.0; return 0;
}
static int p_procs(hwstat_proc_t *v, int max, int *n) {
    size_t sz = 0; unsigned char *b = hw_procs_buf(&sz);
    if (!b) return -1;
    size_t st = (size_t)((struct kinfo_proc *)b)->ki_structsize; int k = 0;
    for (size_t at = 0; at + st <= sz && k < max; at += st, k++) {
        const struct kinfo_proc *p = (const struct kinfo_proc *)(b + at);
        v[k].pid = p->ki_pid;
        snprintf(v[k].name, sizeof v[k].name, "%.*s", COMMLEN, p->ki_comm);
        v[k].run_us = p->ki_runtime;
        v[k].rss = p->ki_rssize < 0 ? 0 : (uint64_t)p->ki_rssize * 16384u;
    }
    *n = k; return 0;
}
static double p_mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }
static double p_wall(void) { return (double)time(NULL); }
const hwstat_ops_t hwstat_ops_real = { &hw_sensors_real, l_model, p_fw, p_uptime, l_boots, l_optime, p_swap, p_procs,
                                       l_title, hwstat_statvfs, p_mono, p_wall };
