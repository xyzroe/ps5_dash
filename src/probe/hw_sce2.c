/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Round 2 steps H8..H16, X3..X5. The sensor calls are shared with ps5-dash: src/ps5/hwstat_ps5.c (console),
   src/core/hwstat_host.c (host mock); only the FPS counter is probe-only.
   Methods (signatures, buffer sizes, units, plausibility ranges): docs/HW-SOURCES.md. */
#include "hw.h"
#include "hw_live.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>


#ifdef __PROSPERO__
#include "../ps5/hwstat_ps5.h"
#define ksym hw_ksym
#define TAIL hw_tail
#define gmap hw_gmap
#define g_opmu hw_sens_mu
#define GUARD_BYTES HW_GUARD_BYTES
int hw_dce_flips(uint64_t *count);   /* below, X3 */
static int l_flips(uint64_t *c) { pthread_mutex_lock(&hw_sens_mu); int rc = hw_dce_flips(c); pthread_mutex_unlock(&hw_sens_mu); return rc; }
#else
static int l_flips(uint64_t *c) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); *c = (uint64_t)(ts.tv_sec * 60 + ts.tv_nsec / 16666667); return 0; }
#endif
__attribute__((constructor)) static void ops_init(void) {
    static hw_sensor_ops_t o;
    if (hw_sensor_ops) return;
    o = hw_sensors_real; o.flips = l_flips; hw_sensor_ops = &o;
}

/* ---- generic steps over the ops (same code path on host with mocks) ---- */
static void kv_f(jbuf_t *j, const char *k, double v, const char *fmt) { jb_key(j, k); jb_printf(j, fmt, v); j->need_comma = 1; }
/* one guarded call: 0 = ran (rc set), 1 = skipped (written), -1 = no op */
#define STEP_CALL(name, opok, expr) \
    (!(opok) ? -1 : hw_call_begin(name) ? (jb_key(j, name), jb_puts(j, "{\"skipped\":\"crashed before\"}"), j->need_comma = 1, 1) \
                                        : ((rc = (expr)), hw_call_end(), 0))
#define OPS hw_sensor_ops

int hw_step_temps(jbuf_t *j) {
    int any = 0, rc, v;
    jb_obj_begin(j);
    v = -1000;
    if (STEP_CALL("sceKernelGetCpuTemperature", OPS && OPS->cpu_temp, OPS->cpu_temp(&v)) == 0) {
        jb_key(j, "cpu"); jb_obj_begin(j); jb_kv_int(j, "rc", rc);
        if (!rc && HW_TEMP_OK(v)) { jb_kv_int(j, "celsius", v); any++; } jb_obj_end(j);
    }
    jb_key(j, "soc"); jb_arr_begin(j);
    for (int i = 0; i < 16; i++) {
        char n[48]; snprintf(n, sizeof n, "sceKernelGetSocSensorTemperature(%d)", i);
        v = -1000;
        jb_val_comma(j); jb_obj_begin(j); jb_kv_int(j, "sensor", i);
        int r = STEP_CALL(n, OPS && OPS->soc_temp, OPS->soc_temp(i, &v));
        if (r == 0) { jb_key(j, "rc"); jb_printf(j, "%d", rc); j->need_comma = 1;
                      if (!rc && HW_TEMP_OK(v)) { jb_kv_int(j, "celsius", v); any++; } }
        jb_obj_end(j);
    }
    jb_arr_end(j);
    jb_kv_str(j, "units", "degC; range check -100..200 as upstream");
    jb_obj_end(j);
    return any ? HW_PASS : HW_FAIL;
}

int hw_step_fan(jbuf_t *j) {
    int rc = -1; uint16_t d = 0xffff;
    jb_obj_begin(j);
    int r = STEP_CALL("sceKernelGetCurrentFanDuty", OPS && OPS->fan, OPS->fan(&d));
    int ok = r == 0 && !rc && hw_fan_ratio(d) >= 0;
    if (r == 0) { jb_kv_int(j, "rc", rc); jb_kv_int(j, "duty_raw", d); }
    if (ok) { kv_f(j, "percent", hw_fan_ratio(d) * 100, "%.1f"); jb_kv_str(j, "units", "duty 0..1024 -> %"); }
    if (r < 0) jb_kv_bool(j, "missing", 1);
    jb_obj_end(j);
    return ok ? HW_PASS : r == 1 ? HW_SKIP : HW_FAIL;
}

int hw_step_power(jbuf_t *j) {
    int rc = -1; uint32_t w[32]; memset(w, 0, sizeof w);
    hw_power_t p; memset(&p, 0, sizeof p);
    jb_obj_begin(j);
    int r = STEP_CALL("sceKernelGetSocPowerConsumption", OPS && OPS->power, OPS->power(w));
    if (r == 0) {
        jb_kv_int(j, "rc", rc);
        if (!rc && hw_power_decode(w, 32, &p)) {
            jb_key(j, "rails"); jb_arr_begin(j);
            for (int i = 0; i < HW_RAILS; i++) {
                if (!p.valid[i]) continue;
                jb_val_comma(j); jb_obj_begin(j); jb_kv_int(j, "rail", i); jb_kv_str(j, "name", hw_rail_names[i]);
                kv_f(j, "w", p.mw[i] / 1000.0, "%.3f"); kv_f(j, "v", p.mv[i] / 1000.0, "%.3f"); kv_f(j, "a", p.ma[i] / 1000.0, "%.3f");
                double pc = (double)p.mv[i] * p.ma[i] / 1e6, pw = p.mw[i] / 1000.0;   /* cross-check P = V*I */
                kv_f(j, "vxi_w", pc, "%.3f"); jb_kv_bool(j, "p_eq_vi", pw < 0.05 || fabs(pc - pw) <= pw * 0.1 + 0.05);
                jb_obj_end(j);
            }
            jb_arr_end(j);
            kv_f(j, "total_w", p.total_w, "%.3f");
            if (p.peak_w >= 0) kv_f(j, "peak_w", p.peak_w, "%.3f");
            if (p.die_c > -1000) kv_f(j, "die_c", p.die_c, "%.1f");
            if (p.peak_c > -1000) kv_f(j, "peak_c", p.peak_c, "%.0f");
        }
        jb_key(j, "u32"); jb_arr_begin(j);
        for (int i = 0; i < 28; i++) { jb_val_comma(j); jb_printf(j, "%u", w[i]); }
        jb_arr_end(j);
        jb_kv_str(j, "note", "total = rails 0+1; rails 2/3 = highest rails 0/1 since boot (word 26 = their sum), not part of the total; word 25 = die temperature, m degC; word 27 = highest temperature");
    } else if (r < 0) jb_kv_bool(j, "missing", 1);
    jb_obj_end(j);
    return p.rails ? HW_PASS : r == 1 ? HW_SKIP : HW_FAIL;
}

int hw_step_clocks(jbuf_t *j) {
    int rc = -1, any = 0; uint32_t m[64]; int c[32];
    memset(m, 0, sizeof m); memset(c, 0, sizeof c);
    jb_obj_begin(j);
    if (STEP_CALL("sceKernelGetSocClock", OPS && OPS->soc_clock, OPS->soc_clock(m)) == 0) {
        jb_key(j, "soc"); jb_obj_begin(j); jb_kv_int(j, "rc", rc);
        jb_key(j, "domains"); jb_arr_begin(j);
        for (int d = 0; d < 64; d++) {
            if (!m[d]) continue;
            jb_val_comma(j); jb_obj_begin(j); jb_kv_int(j, "d", d); jb_kv_int(j, "mhz", m[d]);
            if (*hw_soc_domain_name(d)) jb_kv_str(j, "name", hw_soc_domain_name(d));
            if (!hw_mhz_ok(m[d]) || d >= HW_SOC_DOMAINS) jb_kv_bool(j, "out_of_range", 1);
            jb_obj_end(j);
        }
        jb_arr_end(j);
        if (!rc && hw_mhz_ok(m[HW_SOC_GPU])) { jb_kv_int(j, "gpu_mhz", m[HW_SOC_GPU]); any++; }
        jb_obj_end(j);
    }
    if (STEP_CALL("sceKernelGetCpuCoreClock", OPS && OPS->core_clock, OPS->core_clock(c)) == 0) {
        jb_key(j, "cores"); jb_obj_begin(j); jb_kv_int(j, "rc", rc);
        jb_key(j, "mhz"); jb_arr_begin(j);
        for (int i = 0; i < 16; i++) { jb_val_comma(j); if (hw_mhz_ok(c[i])) { jb_printf(j, "%d", c[i]); any += !rc; } else jb_puts(j, "null"); }
        jb_arr_end(j); jb_obj_end(j);
    }
    jb_kv_str(j, "units", "MHz; domain 20 = GPU (900 menu / ~2150 game), 23 memory, 24 fabric (community names)");
    jb_obj_end(j);
    return any ? HW_PASS : HW_FAIL;
}

int hw_step_cpuload(jbuf_t *j) {
    static hw_thread_time_t t[HW_MAXTHREADS + 64];
    hw_load_state_t s; memset(&s, 0, sizeof s);
    int rc = -1, n = 0, lanes = 0;
    jb_obj_begin(j);
    for (int round = 0; round < 2; round++) {
        if (round) usleep(1000000);
        n = HW_MAXTHREADS;
        int r = STEP_CALL("sceKernelGetCpuUsage", OPS && OPS->cpu_usage, OPS->cpu_usage(t, &n));
        if (r < 0) { jb_kv_bool(j, "missing", 1); break; }
        if (r == 1) break;
        if (rc || n <= 0 || n > HW_MAXTHREADS) { jb_kv_int(j, "rc", rc); jb_kv_int(j, "threads", n); break; }
        struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
        if (!hw_call_begin("sceKernelGetThreadName")) {
            lanes = hw_load_update(&s, t, n, ts.tv_sec + ts.tv_nsec / 1e9, OPS->thread_name, NULL);
            hw_call_end();
        }
        if (round) { jb_kv_int(j, "rc", rc); jb_kv_int(j, "threads", n); }
    }
    if (lanes) {
        kv_f(j, "avg_pct", hw_load_avg(&s) * 100, "%.1f");
        jb_key(j, "lanes_pct"); jb_arr_begin(j);
        for (int l = 0; l < HW_LANES; l++) { jb_val_comma(j); if (s.have[l]) jb_printf(j, "%.1f", s.load[l] * 100); else jb_puts(j, "null"); }
        jb_arr_end(j);
    }
    jb_kv_str(j, "method", "1 - idle-thread run time / wall time over 1 s; idle threads SceIdleCpuN, lane 13 = SceIdleCpuRv");
    jb_obj_end(j);
    return lanes ? HW_PASS : HW_FAIL;
}

/* ---- storage content counts (H16): bounded walk, names never reported ---- */
#include <dirent.h>
#include <sys/stat.h>
typedef struct { long files, dirs; unsigned long long bytes; int capped; } hw_tree_t;
static void tree(const char *p, int depth, hw_tree_t *t) {
    if (depth > 4 || t->files + t->dirs > 20000) { t->capped = 1; return; }
    DIR *d = opendir(p);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char q[512]; snprintf(q, sizeof q, "%s/%s", p, e->d_name);
        struct stat st;
        if (lstat(q, &st)) continue;
        if (S_ISDIR(st.st_mode)) { t->dirs++; tree(q, depth + 1, t); }
        else if (S_ISREG(st.st_mode)) { t->files++; t->bytes += (unsigned long long)st.st_size; }
        if (t->files + t->dirs > 20000) { t->capped = 1; break; }
    }
    closedir(d);
}
static int count_dirs(const char *p) {
    DIR *d = opendir(p); if (!d) return -1;
    int n = 0; struct dirent *e;
    while ((e = readdir(d))) if (e->d_name[0] != '.') n++;
    closedir(d); return n;
}
static void storage_json(jbuf_t *j) {
    jb_key(j, "storage"); jb_obj_begin(j);
    static const char *apps[] = { "/user/app", "/system_data/priv/appmeta", "/mnt/ext0/user/app", "/mnt/ext1/user/app", NULL };
    jb_key(j, "installed_entries"); jb_obj_begin(j);
    for (int i = 0; apps[i]; i++) { int n = count_dirs(apps[i]); if (n >= 0) jb_kv_int(j, apps[i], n); }
    jb_obj_end(j);
    static const char *av[] = { "/user/av_contents/photo", "/user/av_contents/video", "/user/av_contents/thumbnails", NULL };
    jb_key(j, "captures"); jb_obj_begin(j);
    for (int i = 0; av[i]; i++) {
        hw_tree_t t; memset(&t, 0, sizeof t); tree(av[i], 0, &t);
        jb_key(j, av[i]); jb_obj_begin(j); jb_kv_int(j, "files", t.files); jb_kv_int(j, "bytes", (long long)t.bytes);
        if (t.capped) jb_kv_bool(j, "capped", 1); jb_obj_end(j);
    }
    jb_obj_end(j);
    jb_kv_str(j, "note", "counts only (no names); mounts/free space: H5");
    jb_obj_end(j);
}

#ifdef __PROSPERO__
#include <fcntl.h>
#include <errno.h>
#include <stddef.h>
#include <sys/ioctl.h>
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <ps5/kernel.h>

/* simple guarded call: name, rc + raw words. a/b: guarded scratch slots 5/6 */
#define G_BEGIN(name, type, f) __typeof__(type) f = (type)ksym(name); jb_key(j, name); jb_obj_begin(j); \
    if (!f) jb_kv_bool(j, "missing", 1); else if (hw_call_begin(name)) jb_kv_str(j, "skipped", "crashed before"); else
#define G_END() jb_obj_end(j)
static void raw_words(jbuf_t *j, const char *k, unsigned char *b, int nw) {
    hw_raw_mask(b, (size_t)nw * 4);
    const uint32_t *w = (const uint32_t *)b;
    while (nw > 0 && !w[nw - 1]) nw--;
    jb_key(j, k); jb_arr_begin(j);
    for (int i = 0; i < nw; i++) { jb_val_comma(j); jb_printf(j, "%u", w[i]); }
    jb_arr_end(j);
}

int hw_step_sysinfo(jbuf_t *j) {
    int any = 0;
    jb_obj_begin(j);
    pthread_mutex_lock(&g_opmu);
    { G_BEGIN("sceKernelGetSystemSwVersion", int (*)(void *), f) {
        unsigned char *o = TAIL(5, 1, 256); memset(o, 0, 256); *(uint32_t *)o = 0x28;
        int rc = f(o); hw_call_end(); char v[40]; hw_swver_decode(o, 0x28, v, sizeof v);
        jb_kv_int(j, "rc", rc); if (!rc) { jb_kv_str(j, "version", v); any++; } } G_END(); }
    { G_BEGIN("sceKernelGetBasicProductShape", int (*)(int *), f) {
        int *o = (int *)TAIL(5, 1, 64); memset(o, 0, 64); *o = -1;
        int rc = f(o); hw_call_end(); jb_kv_int(j, "rc", rc); jb_kv_int(j, "shape", *o); any += !rc; } G_END(); }
    { G_BEGIN("sceKernelGetHwModelName", int (*)(char *), f) {
        char *o = (char *)TAIL(5, 1, 1024); memset(o, 0, 1024);
        int rc = f(o); hw_call_end(); o[63] = 0; jb_kv_int(j, "rc", rc); if (!rc) jb_kv_str(j, "model", o); } G_END(); }
    pthread_mutex_unlock(&g_opmu);
    char fw[16]; hw_fw_bcd(kernel_get_fw_version(), fw, sizeof fw);
    jb_kv_str(j, "kernel_fw", fw);
    jb_kv_str(j, "note_fw", "kernel_get_fw_version (packed BCD) may differ from sceKernelGetSystemSwVersion: chains spoof the latter");
    struct timeval bt; size_t l = sizeof bt;
    if (!hw_sysctlbyname("kern.boottime", &bt, &l) && bt.tv_sec > 0) {
        jb_kv_int(j, "boot_time_unix", bt.tv_sec); jb_kv_int(j, "uptime_s", (long long)(time(NULL) - bt.tv_sec)); any++;
    }
    jb_obj_end(j);
    return any ? HW_PASS : HW_FAIL;
}

int hw_step_mem2(jbuf_t *j) {
    int any = 0; long long v, w;
    jb_obj_begin(j);
    jb_key(j, "sce"); hw_sce_mem(j); j->need_comma = 1;
    { G_BEGIN("sceKernelConfiguredFlexibleMemorySize", int (*)(size_t *), f) {
        size_t *o = (size_t *)TAIL(5, 1, 64); memset(o, 0, 64);
        int rc = f(o); hw_call_end(); jb_kv_int(j, "rc", rc); if (!rc) { jb_kv_int(j, "bytes", (long long)*o); any++; } } G_END(); }
    const long long page = 16384;
    if (!hw_sysctl_num("vm.swap_total", &v) && !hw_sysctl_num("vm.swap_avail", &w) && v > 0) {
        jb_kv_int(j, "swap_total_bytes", v); jb_kv_int(j, "swap_free_bytes", w * page); any++;
    }
    if (!hw_sysctl_num("vm.stats.vm0.v_wire_count", &v)) { jb_kv_int(j, "wired_vm0_bytes", v * page); any++; }
    if (!hw_sysctl_num("vm.stats.vm10.v_wire_count", &v)) { jb_kv_int(j, "wired_vm10_bytes", v * page); any++; }
    jb_kv_str(j, "note", "swap_avail and v_wire_count in 16 KB pages (vm.stats.vm.* totals are refused on 13.60 per upstream)");
    jb_obj_end(j);
    return any ? HW_PASS : HW_FAIL;
}

int hw_step_icc(jbuf_t *j) {
    int any = 0;
    jb_obj_begin(j);
    pthread_mutex_lock(&g_opmu);
    static const char *st8[] = { "sceKernelIccGetUSBPowerState", "sceKernelIccGetBDPowerState" };
    for (int i = 0; i < 2; i++) { G_BEGIN(st8[i], int (*)(uint8_t *), f) {
        uint8_t *o = TAIL(5, 1, 64); memset(o, 0xff, 64);
        int rc = f(o); hw_call_end(); jb_kv_int(j, "rc", rc); if (!rc && *o <= 1) { jb_kv_int(j, "on", *o); any++; } } G_END(); }
    static const char *cnt[] = { "sceKernelIccGetPowerOperatingTime", "sceKernelIccGetPowerNumberOfBootShutdown",
                                 "sceKernelIccGetCountTime" };
    for (int i = 0; i < 3; i++) { G_BEGIN(cnt[i], int (*)(void *), f) {
        uint32_t *o = (uint32_t *)TAIL(5, 1, 128); memset(o, 0, 128);
        int rc = f(o); hw_call_end(); jb_kv_int(j, "rc", rc);
        uint64_t s; uint32_t b, d; hw_icc_count_t c; int ok = 0;
        if (!rc && i == 0 && !hw_icc_optime(o, 16, &s)) { jb_kv_int(j, "seconds", (long long)s); ok = 1; }
        if (!rc && i == 1 && !hw_icc_boots(o, 16, &b, &d)) { jb_kv_int(j, "boots", b); jb_kv_int(j, "shutdowns", d); ok = 1; }
        if (!rc && i == 2 && !hw_icc_count(o, 16, &c)) {
            jb_kv_int(j, "boots", c.boots); jb_kv_int(j, "shutdowns", c.shutdowns);
            jb_kv_int(j, "rest_in", c.rest_in); jb_kv_int(j, "rest_out", c.rest_out);
            jb_kv_int(j, "on_s", (long long)c.on_s); jb_kv_int(j, "rest_s", (long long)c.rest_s); ok = 1;
        }
        if (!rc && !ok) raw_words(j, "unexpected_u32", (unsigned char *)o, 16);
        any += ok; } G_END(); }
    pthread_mutex_unlock(&g_opmu);
    jb_obj_end(j);
    return any ? HW_PASS : HW_FAIL;
}

/* ---- processes (kinfo_proc; the kernel's ki_structsize is the stride) + foreground game title id ---- */
typedef struct { char name[24]; double cpu_s; unsigned long long rss; int n; } agg_t;
/* title id of the foreground game: eboot.bin whose app info the system hands out (a suspended game has none) */
static int fg_title(unsigned char *b, size_t sz, char *title, int *pid) {
    size_t st = (size_t)((struct kinfo_proc *)b)->ki_structsize;
    for (size_t at = 0; at + st <= sz; at += st) {
        const struct kinfo_proc *k = (const struct kinfo_proc *)(b + at);
        if (strncmp(k->ki_comm, "eboot.bin", COMMLEN)) continue;
        if (hw_call_begin("sceKernelGetAppInfo")) return -3;
        int rc = hw_app_title(k->ki_pid, title); hw_call_end();
        *pid = k->ki_pid;
        return rc == HW_RC_MISSING ? -2 : rc ? -1 : 0;
    }
    return -1;
}
int hw_step_procs2(jbuf_t *j) {
    static agg_t a[128]; int na = 0;
    size_t sz = 0; unsigned char *b = hw_procs_buf(&sz);
    jb_obj_begin(j);
    if (b) {
        size_t st = (size_t)((struct kinfo_proc *)b)->ki_structsize;
        int total = 0;
        for (size_t at = 0; at + st <= sz; at += st, total++) {
            const struct kinfo_proc *k = (const struct kinfo_proc *)(b + at);
            char nm[24]; snprintf(nm, sizeof nm, "%.*s", COMMLEN, k->ki_comm);
            int s = -1;
            for (int i = 0; i < na; i++) if (!strcmp(a[i].name, nm)) { s = i; break; }
            if (s < 0) { if (na >= 128) continue; s = na++; memset(&a[s], 0, sizeof a[s]); snprintf(a[s].name, sizeof a[s].name, "%s", nm); }
            a[s].cpu_s += (double)k->ki_runtime / 1e6;
            a[s].rss += (unsigned long long)(k->ki_rssize < 0 ? 0 : k->ki_rssize) * 16384ULL;
            a[s].n++;
        }
        for (int i = 1; i < na; i++) { agg_t t = a[i]; int k = i - 1; while (k >= 0 && a[k].cpu_s < t.cpu_s) { a[k + 1] = a[k]; k--; } a[k + 1] = t; }
        jb_kv_int(j, "processes", total); jb_kv_int(j, "stride", (long long)st);
        jb_key(j, "by_name_top30"); jb_arr_begin(j);
        for (int i = 0; i < na && i < 30; i++) {
            jb_val_comma(j); jb_obj_begin(j); jb_kv_str(j, "name", a[i].name); kv_f(j, "cpu_s", a[i].cpu_s, "%.1f");
            jb_kv_int(j, "rss_bytes", (long long)a[i].rss); jb_kv_int(j, "n", a[i].n); jb_obj_end(j);
        }
        jb_arr_end(j);
        char title[10] = ""; int pid = 0;
        pthread_mutex_lock(&g_opmu);
        int r = fg_title(b, sz, title, &pid);
        pthread_mutex_unlock(&g_opmu);
        jb_kv_str(j, "foreground_title", r == 0 ? title : NULL);
        jb_kv_str(j, "foreground_note", r == 0 ? "eboot.bin app info +0x10" : r == -2 ? "sceKernelGetAppInfo missing" : "no game in foreground");
    } else jb_kv_str(j, "error", "kern.proc");
    storage_json(j);
    jb_obj_end(j);
    return b ? HW_PASS : HW_FAIL;
}

/* ---- X3 FPS: ioctl 0x80308217 on /dev/dce, selector 0x10000000A, mask 0x8000000000, count at +8.
   Only while a game is in the foreground (a suspended game + /dev/dce is the suspected cause of a kernel crash
   on 12.20 per ps-export-bridge). Output block into a guarded 16 KB mapping. ---- */
struct dce_arg { uint64_t selector, mask, output, reserved[3]; } __attribute__((aligned(64)));
int hw_dce_flips(uint64_t *count) {
    size_t sz = 0; unsigned char *b = hw_procs_buf(&sz);
    char title[10]; int pid;
    if (!b || fg_title(b, sz, title, &pid)) return -1;
    /* fg_title's own marker removed the caller's: set it again, or a crash in the ioctl would leave no trace */
    if (hw_call_begin("dce_flip_counter")) return -1;
    static unsigned long req = 0x80308217UL;
    unsigned char *blk = gmap(7, 1); if (!blk) return -3;
    int fd = open("/dev/dce", O_RDWR);
    if (fd < 0) return -1;
    static struct dce_arg arg;
    memset(blk, 0xA5, GUARD_BYTES); memset(&arg, 0, sizeof arg);
    arg.selector = 0x10000000AULL; arg.mask = 0x8000000000ULL; arg.output = (uint64_t)(uintptr_t)blk;
    int rc = ioctl(fd, req, &arg);
    if (rc < 0 && errno == EINVAL && req == 0x80308217UL) { req = (unsigned long)0xFFFFFFFF80308217ULL; memset(blk, 0xA5, GUARD_BYTES); rc = ioctl(fd, req, &arg); }
    close(fd);
    if (rc < 0) return -1;
    size_t w = GUARD_BYTES; while (w > 0 && blk[w - 1] == 0xA5) w--;
    if (w < 16) return -1;
    memcpy(count, blk + 8, 8);
    return 0;
}
int hw_step_fps(jbuf_t *j) {
    uint64_t c0 = 0, c1 = 0; int rc = -1; double t0 = 0, t1 = 0, f = -1;
    jb_obj_begin(j);
    struct timespec ts;
    int r = STEP_CALL("dce_flip_counter", 1, hw_dce_flips(&c0));
    clock_gettime(CLOCK_MONOTONIC, &ts); t0 = ts.tv_sec + ts.tv_nsec / 1e9;
    if (r == 0 && !rc) {
        usleep(1000000);
        r = STEP_CALL("dce_flip_counter", 1, hw_dce_flips(&c1));
        clock_gettime(CLOCK_MONOTONIC, &ts); t1 = ts.tv_sec + ts.tv_nsec / 1e9;
        if (r == 0 && !rc) f = hw_fps_calc(c0, t0, c1, t1);
    }
    jb_kv_int(j, "rc", rc);
    if (f >= 0) kv_f(j, "fps", f, "%.1f"); else jb_kv_str(j, "note", "no figure: no game in foreground, /dev/dce refused, or counter jump");
    jb_obj_end(j);
    return f >= 0 ? HW_PASS : HW_FAIL;
}

int hw_step_pagetables(jbuf_t *j) {
    int any = 0;
    jb_obj_begin(j);
    static const char *nm[] = { "get_page_table_stats(cpu)", "get_page_table_stats(gpu)" };
    int (*f)(int, int, int *, int *) = (int (*)(int, int, int *, int *))ksym("get_page_table_stats");
    for (int t = 1; t <= 2; t++) {
        jb_key(j, nm[t - 1]); jb_obj_begin(j);
        if (!f) jb_kv_bool(j, "missing", 1);
        else if (hw_call_begin(nm[t - 1])) jb_kv_str(j, "skipped", "crashed before");
        else {
            int *o = (int *)TAIL(5, 1, 64); memset(o, 0xff, 64);
            int rc = f(0, t, &o[0], &o[1]); hw_call_end();
            jb_kv_int(j, "rc", rc); jb_kv_int(j, "total", o[0]); jb_kv_int(j, "free", o[1]);
            any += !rc && o[0] > 0 && o[1] >= 0 && o[1] <= o[0];
        }
        jb_obj_end(j);
    }
    jb_obj_end(j);
    return any ? HW_PASS : HW_FAIL;
}

/* ---- X5: read-only getters seen in the SDK stubs / ps5-exporter's dev probe; unknown layouts -> raw words.
   Two guarded pointers per call (covers f(void), f(p), f(p,p)). Deliberately NOT called: sceKernelIccGetHwInfo,
   sceKernelGetMainSocId (may carry board/chip identifiers), Icc*Log (large), anything Set/Control/Notify. ---- */
int hw_step_extra(jbuf_t *j) {
    static const char *fns[] = {
        "sceKernelGetCpumode", "sceKernelGetCpumodeGame", "sceKernelGetUniversalMode", "sceKernelIccGetThermalAlert",
        "sceKernelIccIsThermalAlert", "sceKernelIccGetPowerUpCause", "sceKernelIccGetCPMode", "sceKernelIccGetCountTime",
        "sceKernelIccGetBootTimestamp", "sceKernelIccGetFloydVersion", "sceKernelIccGetBDDriveChuckingState",
        "sceKernelKernelHeapUsage", "sceKernelGetBioUsageAll", "sceKernelGetCpuUsageAll", NULL };
    int any = 0;
    jb_obj_begin(j);
    pthread_mutex_lock(&g_opmu);
    for (int i = 0; fns[i]; i++) {
        G_BEGIN(fns[i], long (*)(void *, void *), f) {
            unsigned char *a = TAIL(5, 1, 4096), *b = TAIL(6, 1, 4096);
            memset(a, 0, 4096); memset(b, 0, 4096);
            long rc = f(a, b); hw_call_end();
            jb_kv_int(j, "ret", rc); jb_key(j, "ret_hex"); jb_printf(j, "\"0x%08x\"", (unsigned)rc); j->need_comma = 1;
            raw_words(j, "p1_u32", a, 32); raw_words(j, "p2_u32", b, 8);
            any++;
        } G_END();
    }
    /* sceKernelGetCpuUsageProc(pid, buf, &count) for our own pid (ps5-exporter dev probe signature) */
    { G_BEGIN("sceKernelGetCpuUsageProc", int (*)(int, void *, int *), f) {
        unsigned char *a = TAIL(5, 1, 4096); int *n = (int *)TAIL(6, 1, 64);
        memset(a, 0, 4096); *n = 64;
        int rc = f(getpid(), a, n); hw_call_end();
        jb_kv_int(j, "rc", rc); jb_kv_int(j, "count", *n); raw_words(j, "u32", a, 40); any++; } G_END(); }
    pthread_mutex_unlock(&g_opmu);
    jb_kv_str(j, "note", "raw words, printable runs >= 5 masked; meanings to be worked out from several runs (menu vs game)");
    jb_obj_end(j);
    return any ? HW_PASS : HW_FAIL;
}
#else /* host fixtures */
int hw_step_sysinfo(jbuf_t *j) {
    unsigned char blk[0x28] = { 0x28, 0, 0, 0, 0, 0, 0, 0, '1', '2', '.', '6', '0', 0 };
    char v[40], fw[16]; hw_swver_decode(blk, sizeof blk, v, sizeof v); hw_fw_bcd(0x12600001u, fw, sizeof fw);
    jb_obj_begin(j); jb_kv_bool(j, "fixture", 1);
    jb_key(j, "sceKernelGetSystemSwVersion"); jb_obj_begin(j); jb_kv_int(j, "rc", 0); jb_kv_str(j, "version", v); jb_obj_end(j);
    jb_kv_str(j, "kernel_fw", fw); jb_obj_end(j);
    return HW_PASS;
}
int hw_step_mem2(jbuf_t *j) {
    jb_obj_begin(j); jb_kv_bool(j, "fixture", 1); jb_key(j, "sce"); hw_sce_mem(j); j->need_comma = 1;
    jb_kv_int(j, "swap_total_bytes", 1073741824LL); jb_kv_int(j, "wired_vm0_bytes", 1879048192LL); jb_obj_end(j);
    return HW_PASS;
}
int hw_step_icc(jbuf_t *j) {
    jb_puts(j, "{\"fixture\":true,\"sceKernelIccGetUSBPowerState\":{\"rc\":0,\"on\":1},\"sceKernelIccGetPowerOperatingTime\":{\"rc\":0,\"seconds\":5400000}}");
    return HW_PASS;
}
int hw_step_procs2(jbuf_t *j) {
    jb_obj_begin(j); jb_kv_bool(j, "fixture", 1); jb_kv_str(j, "foreground_title", hw_title_id_ok("PPSA01234") ? "PPSA01234" : NULL);
    storage_json(j); jb_obj_end(j);
    return HW_PASS;
}
int hw_step_fps(jbuf_t *j) { (void)j; jb_puts(j, "{\"fixture\":true,\"note\":\"host: no /dev/dce\"}"); return HW_SKIP; }
int hw_step_pagetables(jbuf_t *j) { jb_puts(j, "{\"fixture\":true}"); return HW_SKIP; }
int hw_step_extra(jbuf_t *j) { jb_puts(j, "{\"fixture\":true}"); return HW_SKIP; }
#endif
