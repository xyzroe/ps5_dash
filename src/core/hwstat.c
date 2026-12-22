/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "hwstat.h"
#include "jsonp.h"
#include "log.h"
#include "sse.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

const hwstat_ops_t *hwstat_ops = &hwstat_ops_real;
#define OPS hwstat_ops
#define RETRY_S 60.0            /* after two errors in a row */
#define JUMP_S  10.0            /* a longer gap than expected = rest mode: drop the baselines */
#define SLOW_MS 100.0           /* three ticks in a row above: double the periods (once) */

/* ---- functions: crash marker, skip, errors ---- */
enum { F_CPU_TEMP, F_SOC_TEMP, F_FAN, F_POWER, F_SOC_CLOCK, F_CORE_CLOCK, F_CPU_USAGE, F_THREAD_NAME, F_SWAP, F_PROCS,
       F_APP_INFO, F_DISKS, F_MODEL, F_FW, F_UPTIME, F_BOOTS, F_OPTIME, NF };
static const char *const f_name[NF] = {
    "sceKernelGetCpuTemperature", "sceKernelGetSocSensorTemperature", "sceKernelGetCurrentFanDuty",
    "sceKernelGetSocPowerConsumption", "sceKernelGetSocClock", "sceKernelGetCpuCoreClock", "sceKernelGetCpuUsage",
    "sceKernelGetThreadName", "vm.swap", "kern.proc", "sceKernelGetAppInfo", "statvfs", "sceKernelGetHwModelName",
    "kernel_get_fw_version", "kern.boottime", "sceKernelIccGetPowerNumberOfBootShutdown", "sceKernelIccGetPowerOperatingTime" };
enum { R_NONE, R_MISSING, R_ERROR, R_RANGE, R_SKIPPED, R_HUNG };
static const char *const r_name[] = { "", "missing", "error", "range", "skipped", "hung" };
typedef struct { int skip, ok, fails, reason; double retry; long at_poll; } fn_t;
static fn_t g_f[NF];
static long g_poll;             /* serial number of the current poll */
static int g_cur = -1;          /* function in flight */
static double g_cur_at;
static int g_hung;              /* the worker is stuck in g_cur */
static int g_ok_dirty, g_keyed;

/* ---- values ---- */
enum { G_TEMPS, G_COOLING, G_POWER, G_CLOCKS, G_CPU, G_MEMORY, G_STORAGE, G_GAME, G_SYSTEM, NG };
static const char *const g_name[NG] = { "temps", "cooling", "power", "clocks", "cpu", "memory", "storage", "game", "system" };
static const int g_every[NG] = { 1, 1, 1, 1, 1, 4, 20, 4, 0 };   /* period in ticks; 0 = once */
enum { S_PENDING, S_HAVE, S_UNAVAILABLE };
typedef struct { const char *id, *kind, *path; } disk_def_t;
static const disk_def_t d_def[] = {
    { "internal", "internal", "/user" }, { "ext0", "ext", "/mnt/ext0" }, { "ext1", "ext", "/mnt/ext1" },
    { "usb0", "usb", "/mnt/usb0" }, { "usb1", "usb", "/mnt/usb1" }, { "usb2", "usb", "/mnt/usb2" }, { "usb3", "usb", "/mnt/usb3" },
    { "usb4", "usb", "/mnt/usb4" }, { "usb5", "usb", "/mnt/usb5" }, { "usb6", "usb", "/mnt/usb6" }, { "usb7", "usb", "/mnt/usb7" } };
#define NDISK (int)(sizeof d_def / sizeof *d_def)
typedef struct {
    struct { int st, reason; double at; } g[NG];
    double cpu_c, soc_max, soc_c[16], fan, soc_w, peak_w, gpu, cpu, cores[8], load, lanes[HW_LANES];
    double game_b, swap_used, swap_total, game_cpu, nproc, uptime, uptime_at, boots, on_s;   /* NAN = no figure */
    struct { int def; double total, avail; } disk[11]; int ndisk;
    struct { char name[24]; double pct; } top[5]; int ntop;
    char title[10], model[16], fw[8];
} snap_t;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;   /* everything shared; never held around a sensor call */
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER, g_wcv = PTHREAD_COND_INITIALIZER;
static snap_t W, g_snap;        /* W: poll thread only; g_snap: published copy */
static char g_dir[192], g_ver[64], g_marker[256];
static volatile int *g_quit;
static int g_enabled = 1, g_started, g_job = -1, g_restart;
static double g_keep_until, g_tick_s = 3.0, g_keep_s = 10.0, g_hang_s = 2.0;
static int g_factor = 1;
/* baselines of the differences (poll thread only) */
static hw_load_state_t g_load;
static hw_thread_time_t *g_thr;
static double g_name_retry, g_last_mono, g_last_wall;
#define MAXPROC 512
static hwstat_proc_t g_pr[2][MAXPROC];
static int g_npr, g_pi; static double g_pr_at;

static void path_of(char *o, size_t cap, const char *f) { snprintf(o, cap, "%s/%s", g_dir, f); }
static void put_file(const char *name, const char *txt) {      /* NULL = delete */
    char p[256]; path_of(p, sizeof p, name);
    if (!txt) { unlink(p); return; }
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    if (write(fd, txt, strlen(txt)) < 0) { /* best effort */ }
    fsync(fd); close(fd);
}
static void save_skip(void) {
    char b[1200] = ""; size_t n = 0;
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < NF; i++) if (g_f[i].skip) n += (size_t)snprintf(b + n, sizeof b - n, "%s\n", f_name[i]);
    pthread_mutex_unlock(&g_mu);
    put_file("hw-skip.txt", n ? b : NULL);
}
static void ok_key(char *o, size_t cap) {
    char fw[16] = ""; OPS->fw(fw, sizeof fw);
    snprintf(o, cap, "%s|%s", fw, g_ver);
}
static void save_ok(void) {
    char k[96]; ok_key(k, sizeof k);
    jbuf_t j; jb_init(&j); jb_obj_begin(&j); jb_kv_str(&j, "key", k); jb_key(&j, "ok"); jb_arr_begin(&j);
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < NF; i++) if (g_f[i].ok) { jb_val_comma(&j); jb_str(&j, f_name[i]); }
    g_ok_dirty = 0;
    pthread_mutex_unlock(&g_mu);
    jb_arr_end(&j); jb_obj_end(&j);
    if (!j.oom) put_file("hw-ok.json", j.buf);
    jb_free(&j);
}
static int f_find(const char *n) { for (int i = 0; i < NF; i++) if (!strcmp(f_name[i], n)) return i; return -1; }
static size_t get_file(const char *name, char *b, size_t cap) {
    char p[256]; path_of(p, sizeof p, name);
    FILE *f = fopen(p, "r"); if (!f) { b[0] = 0; return 0; }
    size_t n = fread(b, 1, cap - 1, f); fclose(f); b[n] = 0; return n;
}
/* calls verified by an earlier run of the same firmware + version need no marker (first poll: needs the fw version) */
static void load_ok(void) {
    char b[2048], k[96]; size_t n = get_file("hw-ok.json", b, sizeof b);
    jnode_t *r = n ? jp_parse(b, n, NULL, 0) : NULL;
    ok_key(k, sizeof k);
    const jnode_t *a = r && !strcmp(jp_str(r, "key", ""), k) ? jp_get(r, "ok") : NULL;
    pthread_mutex_lock(&g_mu);
    for (const jnode_t *e = a ? a->child : NULL; e; e = e->next) { int i = e->t == JN_STR ? f_find(e->s) : -1; if (i >= 0) g_f[i].ok = 1; }
    pthread_mutex_unlock(&g_mu);
    jp_free(r);
}

/* 1 = call it now */
static int f_go(int f) {
    pthread_mutex_lock(&g_mu);
    fn_t *x = &g_f[f];
    int go = !x->skip && !(x->fails >= 2 && OPS->mono() < x->retry), mark = go && !x->ok;
    pthread_mutex_unlock(&g_mu);
    if (!go) return 0;
    if (mark) put_file("hw-inflight.txt", f_name[f]);
    pthread_mutex_lock(&g_mu); g_cur = f; g_cur_at = OPS->mono(); pthread_mutex_unlock(&g_mu);
    return 1;
}
/* r = R_NONE or why the answer is unusable; returns 1 if the values may be used */
static int f_done(int f, int r) {
    pthread_mutex_lock(&g_mu);
    fn_t *x = &g_f[f];
    int mark = !x->ok, late = x->skip;          /* late: came back after it was declared hung; stays skipped */
    g_cur = -1; g_hung = 0;
    if (!late) {
        x->reason = r;
        if (r == R_NONE) { x->fails = 0; x->at_poll = g_poll; if (!x->ok) { x->ok = 1; g_ok_dirty = 1; } }
        else { if (x->fails < 1000) x->fails++; x->retry = OPS->mono() + RETRY_S - 1; }
    }
    pthread_mutex_unlock(&g_mu);
    if (mark) put_file("hw-inflight.txt", NULL);
    if (late) lg("hw: %s answered late, stays off", f_name[f]);
    return !late && r == R_NONE;
}
static int rc_reason(int rc) { return rc == 0 ? R_NONE : rc == HW_RC_MISSING ? R_MISSING : R_ERROR; }
/* no usable value now: keep the previous one after a single error, drop it otherwise */
static int f_drop(int f) { return g_f[f].skip || g_f[f].fails != 1; }
static double in_range(double v, double lo, double hi) { return v >= lo && v <= hi ? v : NAN; }
#define NONE(v) ((v) != (v))      /* NAN; isnan() warns in the SDK headers */

/* ---- readers (poll thread, one call at a time) ---- */
static void rd_cpu_temp(void) {
    if (f_go(F_CPU_TEMP)) {
        int v = -1000, rc = OPS->s->cpu_temp(&v);
        double c = in_range(v, 1, 130);
        if (f_done(F_CPU_TEMP, rc ? rc_reason(rc) : NONE(c) ? R_RANGE : R_NONE)) { W.cpu_c = c; return; }
    }
    if (f_drop(F_CPU_TEMP)) W.cpu_c = NAN;
}
static void rd_soc_temp(void) {
    if (f_go(F_SOC_TEMP)) {
        double c[16], mx = NAN; int rc0 = 0;
        for (int i = 0; i < 16; i++) {
            int v = -1000, rc = OPS->s->soc_temp(i, &v);
            c[i] = rc ? NAN : in_range(v, 1, 130);
            if (rc && !rc0) rc0 = rc;
            if (!NONE(c[i]) && !(mx >= c[i])) mx = c[i];
            if (rc == HW_RC_MISSING) { for (i++; i < 16; i++) c[i] = NAN; }
        }
        if (f_done(F_SOC_TEMP, !NONE(mx) ? R_NONE : rc0 ? rc_reason(rc0) : R_RANGE)) { memcpy(W.soc_c, c, sizeof c); W.soc_max = mx; return; }
    }
    if (f_drop(F_SOC_TEMP)) { W.soc_max = NAN; for (int i = 0; i < 16; i++) W.soc_c[i] = NAN; }
}
static void rd_fan(void) {
    if (f_go(F_FAN)) {
        uint16_t d = 0xffff; int rc = OPS->s->fan(&d); double r = hw_fan_ratio(d);
        if (f_done(F_FAN, rc ? rc_reason(rc) : r < 0 ? R_RANGE : R_NONE)) { W.fan = r * 100; return; }
    }
    if (f_drop(F_FAN)) W.fan = NAN;
}
static void rd_power(void) {
    if (f_go(F_POWER)) {
        static uint32_t w[64]; hw_power_t p; memset(w, 0, sizeof w); memset(&p, 0, sizeof p);
        int rc = OPS->s->power(w);
        double now = NAN, peak = NAN;
        if (!rc && hw_power_decode(w, 28, &p) && p.valid[0] && (p.valid[1] || !w[3])) {
            now = in_range(p.total_w, 0.1, 400);
            if (w[26] == w[6] + w[9]) peak = in_range(p.peak_w, 0.1, 400);   /* else the layout is another one */
        }
        if (f_done(F_POWER, rc ? rc_reason(rc) : NONE(now) ? R_RANGE : R_NONE)) { W.soc_w = now; W.peak_w = peak; return; }
    }
    if (f_drop(F_POWER)) W.soc_w = W.peak_w = NAN;
}
static void rd_clocks(void) {
    int got = 0;
    if (f_go(F_SOC_CLOCK)) {
        static uint32_t m[64]; memset(m, 0, sizeof m);
        int rc = OPS->s->soc_clock(m); double v = in_range(m[HW_SOC_GPU], 100, 4000);
        got = f_done(F_SOC_CLOCK, rc ? rc_reason(rc) : NONE(v) ? R_RANGE : R_NONE);
        if (got) W.gpu = v;
    }
    if (!got && f_drop(F_SOC_CLOCK)) W.gpu = NAN;
    got = 0;
    if (f_go(F_CORE_CLOCK)) {
        static int m[32]; memset(m, 0, sizeof m);
        int rc = OPS->s->core_clock(m); double c[8], mx = NAN;
        for (int i = 0; i < 8; i++) { c[i] = in_range(m[i], 100, 6000); if (!NONE(c[i]) && !(mx >= c[i])) mx = c[i]; }
        got = f_done(F_CORE_CLOCK, rc ? rc_reason(rc) : NONE(mx) ? R_RANGE : R_NONE);
        if (got) { memcpy(W.cores, c, sizeof c); W.cpu = mx; }
    }
    if (!got && f_drop(F_CORE_CLOCK)) { W.cpu = NAN; for (int i = 0; i < 8; i++) W.cores[i] = NAN; }
}
/* 1 - idle time of the 16 idle threads between two ticks. Their names are looked up once, the tids are remembered */
static void rd_load(void) {
    int n = HW_MAXTHREADS, ok = 0;
    if (!g_thr) g_thr = calloc(HW_MAXTHREADS + 64, sizeof *g_thr);
    if (g_thr && f_go(F_CPU_USAGE)) {
        int rc = OPS->s->cpu_usage(g_thr, &n);
        ok = f_done(F_CPU_USAGE, rc ? rc_reason(rc) : n <= 0 || n > HW_MAXTHREADS ? R_RANGE : R_NONE);
    }
    W.load = NAN; for (int l = 0; l < HW_LANES; l++) W.lanes[l] = NAN;
    if (!ok) return;
    double at = OPS->mono(); int known = 1;
    if (g_load.last_at > 0 && at - g_load.last_at > JUMP_S) g_load.last_at = 0;
    for (int l = 0; l < HW_LANES; l++) known &= g_load.tid[l] != 0;
    int look = !known && at >= g_name_retry && f_go(F_THREAD_NAME);
    int lanes = hw_load_update(&g_load, g_thr, n, at, look ? OPS->s->thread_name : NULL, NULL);
    if (look) {
        int any = 0; for (int l = 0; l < HW_LANES; l++) any |= g_load.tid[l] != 0;
        g_name_retry = at + RETRY_S;
        f_done(F_THREAD_NAME, any ? R_NONE : R_ERROR);
    }
    if (lanes) W.load = hw_load_avg(&g_load) * 100;
    for (int l = 0; l < HW_LANES; l++) if (g_load.have[l]) W.lanes[l] = g_load.load[l] * 100;
}
static void rd_swap(void) {
    if (f_go(F_SWAP)) {
        double t = 0, a = 0; int rc = OPS->swap(&t, &a);
        int ok = t >= 0 && t <= 1099511627776.0 && a >= 0 && a <= t;
        if (f_done(F_SWAP, rc ? rc_reason(rc) : ok ? R_NONE : R_RANGE)) { W.swap_total = t; W.swap_used = t - a; return; }
    }
    if (f_drop(F_SWAP)) W.swap_total = W.swap_used = NAN;
}
/* processes: game (title id, memory, CPU share), five busiest names, count */
static void rd_procs(void) {
    hwstat_proc_t *v = g_pr[!g_pi], *old = g_pr[g_pi]; int n = 0, ok = 0;
    if (f_go(F_PROCS)) { int rc = OPS->procs(v, MAXPROC, &n); ok = f_done(F_PROCS, rc ? rc_reason(rc) : n <= 0 ? R_RANGE : R_NONE); }
    if (!ok) {
        if (f_drop(F_PROCS)) { W.nproc = W.game_b = W.game_cpu = NAN; W.ntop = 0; W.title[0] = 0; }
        g_npr = 0; return;
    }
    double at = OPS->mono(), wall = at - g_pr_at;
    static struct { char name[24]; double run; } ag[MAXPROC]; int na = 0, base = g_npr > 0;
    W.nproc = n; W.game_b = W.game_cpu = NAN; W.title[0] = 0; W.ntop = 0;
    for (int i = 0; i < n; i++) {
        double d = -1;                                    /* CPU seconds since the previous list */
        for (int k = 0; base && k < g_npr; k++) if (old[k].pid == v[i].pid) { if (v[i].run_us >= old[k].run_us) d = (double)(v[i].run_us - old[k].run_us) / 1e6; break; }
        for (char *c = v[i].name; *c; c++) if (*c < 32 || *c > 126) *c = '?';
        if (!W.title[0] && !strcmp(v[i].name, "eboot.bin") && f_go(F_APP_INFO)) {
            char t[10] = ""; int rc = OPS->title(v[i].pid, t);
            /* an error is normal here: a suspended game has no app info */
            if (f_done(F_APP_INFO, rc == HW_RC_MISSING ? R_MISSING : R_NONE) && !rc && hw_title_id_ok(t)) {
                snprintf(W.title, sizeof W.title, "%.9s", t);
                W.game_b = in_range((double)v[i].rss, 1048576, 17179869184.0);
                if (d >= 0) { double s = hw_cpu_share(d, wall, HW_LANES); if (s >= 0) W.game_cpu = s; }
            }
        }
        if (d <= 0 || hw_proc_is_idle(v[i].name)) continue;
        int k = 0; while (k < na && strcmp(ag[k].name, v[i].name)) k++;
        if (k == na) { snprintf(ag[k].name, sizeof ag[k].name, "%s", v[i].name); ag[k].run = 0; na++; }
        ag[k].run += d;
    }
    for (int t = 0; t < 5; t++) {
        int m = -1; for (int k = 0; k < na; k++) if (ag[k].run > 0 && (m < 0 || ag[k].run > ag[m].run)) m = k;
        double s = m < 0 ? -1 : hw_cpu_share(ag[m].run, wall, HW_LANES);
        if (s < 0.05) break;
        snprintf(W.top[t].name, sizeof W.top[t].name, "%s", ag[m].name); W.top[t].pct = s; W.ntop++; ag[m].run = 0;
    }
    g_pi = !g_pi; g_npr = n; g_pr_at = at;
}
static void rd_disks(void) {
    int n = 0;
    for (int i = 0; i < NDISK; i++) {
        if (!f_go(F_DISKS)) break;                        /* a volume that hangs takes only this group down */
        double t = 0, a = 0; int rc = OPS->disk(d_def[i].path, i ? "/mnt" : NULL, &t, &a);
        int good = !rc && t >= 1 && t <= 1e14 && a >= 0 && a <= t;
        /* no such disk is fine; only the internal one must answer */
        if (!f_done(F_DISKS, good || i ? R_NONE : rc ? rc_reason(rc) : R_RANGE)) break;
        if (good) { W.disk[n].def = i; W.disk[n].total = t; W.disk[n].avail = a; n++; }
    }
    if (n || f_drop(F_DISKS)) W.ndisk = n;
}
static void rd_system(void) {
    char m[64] = "", fw[16] = ""; uint32_t w[16]; double v; int rc;
    W.model[0] = W.fw[0] = 0; W.uptime = W.boots = W.on_s = NAN;
    if (f_go(F_MODEL)) {                                  /* only "CFI-xxxxx": whatever follows is not shown */
        rc = OPS->model(m); size_t k = strspn(m, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-");
        int good = !strncmp(m, "CFI-", 4) && k >= 8 && k <= 10;
        if (f_done(F_MODEL, rc ? rc_reason(rc) : good ? R_NONE : R_RANGE)) snprintf(W.model, sizeof W.model, "%.*s", (int)k, m);
    }
    if (f_go(F_FW)) { rc = OPS->fw(fw, sizeof fw); if (f_done(F_FW, rc_reason(rc))) snprintf(W.fw, sizeof W.fw, "%.7s", fw); }
    if (f_go(F_UPTIME)) {
        v = -1; rc = OPS->uptime(&v); v = in_range(v, 0, 1e8);
        if (f_done(F_UPTIME, rc ? rc_reason(rc) : NONE(v) ? R_RANGE : R_NONE)) { W.uptime = v; W.uptime_at = OPS->mono(); }
    }
    if (f_go(F_BOOTS)) {
        uint32_t b = 0, s = 0; memset(w, 0, sizeof w); rc = OPS->icc_boots(w);
        int bad = rc ? 0 : hw_icc_boots(w, 16, &b, &s);
        if (f_done(F_BOOTS, rc ? rc_reason(rc) : bad ? R_RANGE : R_NONE)) W.boots = b;
    }
    if (f_go(F_OPTIME)) {
        uint64_t s = 0; memset(w, 0, sizeof w); rc = OPS->icc_optime(w);
        int bad = rc ? 0 : hw_icc_optime(w, 16, &s);
        if (f_done(F_OPTIME, rc ? rc_reason(rc) : bad ? R_RANGE : R_NONE)) W.on_s = (double)s;
    }
}
int hwstat_statvfs(const char *path, const char *parent, double *total, double *avail) {
    struct stat a, b; struct statvfs s;
    if (stat(path, &a)) return errno == ENOENT ? 1 : -1;
    if (parent && !stat(parent, &b) && a.st_dev == b.st_dev) return 1;    /* an empty /mnt/usbN is just a directory */
    if (statvfs(path, &s)) return -1;
    double fr = (double)(s.f_frsize ? s.f_frsize : s.f_bsize);
    *total = fr * (double)s.f_blocks; *avail = fr * (double)s.f_bavail;
    return 0;
}

/* ---- one poll ---- */
/* group state from its functions: values -> have; else the first reason; else still pending */
static void settle(int g, int have, const int *f, int nf) {
    int fresh = 0, why = R_NONE;
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < nf; i++) {
        const fn_t *x = &g_f[f[i]];
        fresh |= x->at_poll == g_poll && !x->skip;
        if (!why) why = x->skip ? x->skip : x->fails ? x->reason : R_NONE;
    }
    pthread_mutex_unlock(&g_mu);
    W.g[g].reason = have ? R_NONE : why;
    W.g[g].st = have ? S_HAVE : why ? S_UNAVAILABLE : S_PENDING;
    if (have && (fresh || !W.g[g].at)) W.g[g].at = OPS->mono();
}
#define SETTLE(g, have, ...) do { static const int f_[] = { __VA_ARGS__ }; settle(g, have, f_, (int)(sizeof f_ / sizeof *f_)); } while (0)

static void wipe(int all) {      /* poll thread, or before the threads exist */
    snap_t o = W;
    memset(&W, 0, sizeof W);
    W.cpu_c = W.soc_max = W.fan = W.soc_w = W.peak_w = W.gpu = W.cpu = W.load = W.game_b = W.swap_used = W.swap_total = NAN;
    W.game_cpu = W.nproc = W.uptime = W.boots = W.on_s = NAN;
    for (int i = 0; i < 16; i++) W.soc_c[i] = W.lanes[i] = NAN;
    for (int i = 0; i < 8; i++) W.cores[i] = NAN;
    if (!all && o.g[G_SYSTEM].st == S_HAVE) {      /* does not change: shown at once on the next visit */
        W.g[G_SYSTEM] = o.g[G_SYSTEM]; memcpy(W.model, o.model, sizeof o.model); memcpy(W.fw, o.fw, sizeof o.fw);
        W.uptime = o.uptime; W.uptime_at = o.uptime_at; W.boots = o.boots; W.on_s = o.on_s;
    }
    g_load.last_at = 0; g_npr = 0;
}
static void publish_snap(void) { pthread_mutex_lock(&g_mu); g_snap = W; pthread_mutex_unlock(&g_mu); }
void hwstat_poll_begin(void) {
    wipe(0);
    g_last_mono = 0; g_name_retry = 0;
    publish_snap();
}
void hwstat_poll(int n) {
    double m = OPS->mono(), wl = OPS->wall();
    if (!g_keyed) { load_ok(); g_keyed = 1; }
    if (g_last_mono > 0) {
        double dm = m - g_last_mono, dw = wl - g_last_wall;
        if (dm > g_tick_s * g_factor + JUMP_S || fabs(dw - dm) > JUMP_S) { g_load.last_at = 0; g_npr = 0; n = 0; }   /* rest mode */
    }
    g_last_mono = m; g_last_wall = wl;
    pthread_mutex_lock(&g_mu); g_poll++; pthread_mutex_unlock(&g_mu);
    rd_cpu_temp(); rd_fan(); rd_power(); rd_clocks(); rd_load();
    if (n % 2 == 0) rd_soc_temp();
    SETTLE(G_TEMPS, !NONE(W.cpu_c) || !NONE(W.soc_max), F_CPU_TEMP, F_SOC_TEMP);
    SETTLE(G_COOLING, !NONE(W.fan), F_FAN);
    SETTLE(G_POWER, !NONE(W.soc_w), F_POWER);
    SETTLE(G_CLOCKS, !NONE(W.gpu) || !NONE(W.cpu), F_SOC_CLOCK, F_CORE_CLOCK);
    SETTLE(G_CPU, !NONE(W.load), F_CPU_USAGE, F_THREAD_NAME);
    publish_snap();
    if (n == 0 || n % 4 == 1) {          /* 0 and 1: the CPU shares of the processes are there after one tick */
        rd_swap(); rd_procs();
        SETTLE(G_MEMORY, !NONE(W.swap_total) || !NONE(W.game_b), F_SWAP, F_PROCS);
        SETTLE(G_GAME, !NONE(W.nproc), F_PROCS);
        /* the title id cannot be read at all: "no game" would be a lie */
        if (W.g[G_GAME].st == S_HAVE && !W.title[0] && (g_f[F_APP_INFO].skip || g_f[F_APP_INFO].fails)) {
            W.g[G_GAME].st = S_UNAVAILABLE; W.g[G_GAME].reason = g_f[F_APP_INFO].skip ? g_f[F_APP_INFO].skip : g_f[F_APP_INFO].reason;
        }
    }
    if (n == 0) { rd_system(); SETTLE(G_SYSTEM, W.model[0] || W.fw[0] || !NONE(W.uptime), F_MODEL, F_FW, F_UPTIME); }
    publish_snap();
    if (n == 0 || n % 20 == 3) { rd_disks(); SETTLE(G_STORAGE, W.ndisk > 0, F_DISKS); publish_snap(); }
    if (g_ok_dirty) save_ok();
}

/* ---- JSON (g_mu held; s = g_snap) ---- */
static void num(jbuf_t *j, double v, const char *fmt) { if (NONE(v)) jb_puts(j, "null"); else jb_printf(j, fmt, v); }
static void kv(jbuf_t *j, const char *k, double v, const char *fmt) { jb_key(j, k); num(j, v, fmt); j->need_comma = 1; }
static void arr(jbuf_t *j, const char *k, const double *v, int n, const char *fmt) {
    jb_key(j, k); jb_arr_begin(j);
    for (int i = 0; i < n; i++) { jb_val_comma(j); num(j, v[i], fmt); j->need_comma = 1; }
    jb_arr_end(j);
}
/* age = 0: without the running figures (age_ms, uptime): used to see whether a group changed */
static void group_json(jbuf_t *j, int g, double now, int age) {
    const snap_t *s = &g_snap;
    int st = s->g[g].st, why = s->g[g].reason;
    if (g_hung && !(g == G_SYSTEM && st == S_HAVE)) { st = S_UNAVAILABLE; why = R_HUNG; }
    double old = now - s->g[g].at; if (old < 0) old = 0;
    int stale = st == S_HAVE && g_every[g] && old > 3 * g_every[g] * g_tick_s * g_factor;
    jb_obj_begin(j);
    jb_kv_str(j, "status", st == S_HAVE ? (stale ? "stale" : "ok") : st == S_PENDING ? "pending" : "unavailable");
    if (st == S_UNAVAILABLE) jb_kv_str(j, "reason", r_name[why]);
    if (st == S_HAVE) {
        if (age) kv(j, "age_ms", old * 1000, "%.0f");
        switch (g) {
        case G_TEMPS: kv(j, "cpu_c", s->cpu_c, "%.0f"); kv(j, "soc_max_c", s->soc_max, "%.0f"); arr(j, "soc_c", s->soc_c, 16, "%.0f"); break;
        case G_COOLING: kv(j, "fan_pct", s->fan, "%.1f"); break;
        case G_POWER: kv(j, "soc_w", s->soc_w, "%.1f"); kv(j, "soc_peak_w", s->peak_w, "%.1f"); break;
        case G_CLOCKS: kv(j, "gpu_mhz", s->gpu, "%.0f"); kv(j, "cpu_mhz", s->cpu, "%.0f"); arr(j, "cores_mhz", s->cores, 8, "%.0f"); break;
        case G_CPU: kv(j, "load_pct", s->load, "%.1f"); arr(j, "lanes_pct", s->lanes, HW_LANES, "%.1f"); break;
        case G_MEMORY: kv(j, "game_bytes", s->game_b, "%.0f"); kv(j, "swap_used", s->swap_used, "%.0f"); kv(j, "swap_total", s->swap_total, "%.0f"); break;
        case G_STORAGE:
            jb_key(j, "disks"); jb_arr_begin(j);
            for (int i = 0; i < s->ndisk; i++) {
                const disk_def_t *d = &d_def[s->disk[i].def];
                jb_val_comma(j); jb_obj_begin(j); jb_kv_str(j, "id", d->id); jb_kv_str(j, "kind", d->kind);
                kv(j, "total", s->disk[i].total, "%.0f"); kv(j, "free", s->disk[i].avail, "%.0f"); jb_obj_end(j);
            }
            jb_arr_end(j); break;
        case G_GAME:
            jb_kv_str(j, "title_id", s->title[0] ? s->title : NULL); kv(j, "cpu_pct", s->game_cpu, "%.1f"); kv(j, "processes", s->nproc, "%.0f");
            jb_key(j, "top"); jb_arr_begin(j);
            for (int i = 0; i < s->ntop; i++) { jb_val_comma(j); jb_obj_begin(j); jb_kv_str(j, "name", s->top[i].name); kv(j, "cpu_pct", s->top[i].pct, "%.1f"); jb_obj_end(j); }
            jb_arr_end(j); break;
        case G_SYSTEM:
            jb_kv_str(j, "model", s->model[0] ? s->model : NULL); jb_kv_str(j, "fw", s->fw[0] ? s->fw : NULL);
            kv(j, "uptime_s", age ? s->uptime + (now - s->uptime_at) : 0, "%.0f"); kv(j, "boots", s->boots, "%.0f"); kv(j, "on_s", s->on_s, "%.0f"); break;
        }
    }
    jb_obj_end(j);
}
static unsigned long g_sent[NG];            /* hash of the group as last sent */
static unsigned long hash(const char *s) { unsigned long h = 5381; while (*s) h = h * 33 ^ (unsigned char)*s++; return h ? h : 1; }
static char *doc(int changed_only) {
    jbuf_t j; jb_init(&j);
    double now = OPS->mono();
    pthread_mutex_lock(&g_mu);
    jb_obj_begin(&j); jb_kv_int(&j, "schema", 1); jb_key(&j, "groups"); jb_obj_begin(&j);
    for (int g = 0; g < NG; g++) {
        if (changed_only) {
            jbuf_t t; jb_init(&t); group_json(&t, g, now, 0);
            unsigned long h = t.oom || !t.buf ? 0 : hash(t.buf);
            jb_free(&t);
            if (h && h == g_sent[g]) continue;
            g_sent[g] = h;
        }
        jb_key(&j, g_name[g]); group_json(&j, g, now, 1); j.need_comma = 1;
    }
    jb_obj_end(&j); jb_obj_end(&j);
    pthread_mutex_unlock(&g_mu);
    if (j.oom) { jb_free(&j); return NULL; }
    return j.buf;
}
char *hwstat_snapshot(void) { return doc(0); }
char *hwstat_changes(void) { return doc(1); }

/* ---- threads: "poll" does every sensor call; "watch" keeps the schedule, spots a hung call, publishes ---- */
static void until_ts(struct timespec *t, double s) {
    struct timeval n; gettimeofday(&n, NULL);
    double u = (double)n.tv_usec / 1e6 + s; long w = (long)u;
    t->tv_sec = n.tv_sec + w; t->tv_nsec = (long)((u - (double)w) * 1e9);
}
static int watched(double now) { return g_enabled && (g_keep_until > now || sse_clients_topic(SSE_HW) > 0); }
static void send_changes(void) { char *d = hwstat_changes(); if (d) sse_publish_topic(SSE_HW, "hw", d); free(d); }

static void *poll_thread(void *u) {
    (void)u;
    pthread_mutex_lock(&g_mu);
    for (;;) {
        while (g_job < 0) pthread_cond_wait(&g_wcv, &g_mu);
        int n = g_job;
        pthread_mutex_unlock(&g_mu);
        if (n == 0) hwstat_poll_begin();
        hwstat_poll(n);
        pthread_mutex_lock(&g_mu);
        g_job = -1;
        pthread_cond_broadcast(&g_cv);
    }
    return NULL;
}
/* g_mu held: 1 = the call in flight was just declared hung */
static int spot_hang(double now) {
    if (g_cur < 0 || g_hung || now - g_cur_at < (g_cur == F_DISKS ? 5 * g_hang_s : g_hang_s)) return 0;   /* a disk may have to spin up */
    g_hung = 1; g_f[g_cur].skip = R_HUNG;
    return 1;
}
static void *watch_thread(void *u) {
    (void)u;
    int n = 0, on = 0, slow = 0; long polls = 0; double due = 0, sum = 0, top = 0;
    pthread_mutex_lock(&g_mu);
    while (!*g_quit) {
        double now = OPS->mono();
        if (!watched(now)) {
            if (on && polls) lg("hw: polling stopped after %ld polls, %.1f ms on average, %.1f ms at most, period %.0f s", polls, sum / (double)polls, top, g_tick_s * g_factor);
            on = 0;
            pthread_cond_wait(&g_cv, &g_mu);
            continue;
        }
        if (!on || g_restart) {
            if (!on) { polls = 0; sum = top = 0; g_factor = 1; slow = 0; }
            on = 1; n = 0; g_restart = 0; due = now;
            memset(g_sent, 0, sizeof g_sent);      /* everything goes out again */
        }
        if (now < due) {
            struct timespec t; until_ts(&t, due - now);
            pthread_cond_timedwait(&g_cv, &g_mu, &t);
            continue;
        }
        double t0 = now; int hung = 0;
        g_job = n; pthread_cond_signal(&g_wcv);
        while (g_job >= 0) {
            if (g_hung) { pthread_cond_wait(&g_cv, &g_mu); continue; }     /* no second thread: until it comes back or we restart */
            struct timespec t; until_ts(&t, 0.25);
            pthread_cond_timedwait(&g_cv, &g_mu, &t);
            if (spot_hang(OPS->mono())) {
                hung = 1; int f = g_cur;
                pthread_mutex_unlock(&g_mu);
                lg("hw: %s does not return, switched off", f_name[f]);
                save_skip(); send_changes();
                pthread_mutex_lock(&g_mu);
            }
        }
        now = OPS->mono();
        double ms = (now - t0) * 1000;
        if (n > 0 && !hung) {                    /* the first poll also writes crash markers */
            polls++; sum += ms; if (ms > top) top = ms;
            slow = ms > SLOW_MS ? slow + 1 : 0;
            if (slow >= 3 && g_factor == 1) { g_factor = 2; lg("hw: polls take %.0f ms, periods doubled", ms); }
        }
        n++;
        due = t0 + g_tick_s * g_factor; if (due < now) due = now + g_tick_s * g_factor;
        pthread_mutex_unlock(&g_mu);
        send_changes();
        pthread_mutex_lock(&g_mu);
    }
    pthread_mutex_unlock(&g_mu);
    return NULL;
}
static int spawn(void *(*fn)(void *)) {
    pthread_t th; pthread_attr_t at;
    pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256 * 1024);
    int rc = pthread_create(&th, &at, fn, NULL);
    pthread_attr_destroy(&at);
    if (!rc) pthread_detach(th);
    return rc;
}
void hwstat_touch(void) {
    pthread_mutex_lock(&g_mu);
    int start = g_enabled && !g_started && g_quit;
    double now = OPS->mono();
    if (g_enabled) {
        if (g_started && !watched(now)) {          /* back after a pause: old figures must not look current */
            for (int g = 0; g < NG; g++) if (g != G_SYSTEM) g_snap.g[g].st = S_PENDING;
            memset(g_sent, 0, sizeof g_sent);
        }
        g_keep_until = now + g_keep_s;
    }
    if (start) g_started = 1;                      /* threads exist only once the page was opened */
    pthread_cond_broadcast(&g_cv);
    pthread_mutex_unlock(&g_mu);
    if (start && (spawn(poll_thread) || spawn(watch_thread))) lg("hw: threads not started");
}

static double env_ms(const char *k, double def) { const char *e = getenv(k); int v = e ? atoi(e) : 0; return v > 0 ? v / 1000.0 : def; }
void hwstat_init(const char *data_dir, const char *version, volatile int *quit) {
    char b[1200];
    pthread_mutex_lock(&g_mu);
    snprintf(g_dir, sizeof g_dir, "%s", data_dir); snprintf(g_ver, sizeof g_ver, "%s", version);
    g_quit = quit; path_of(g_marker, sizeof g_marker, "hw-inflight.txt");
    g_tick_s = env_ms("PS5DASH_HW_TICK_MS", 3.0); g_keep_s = env_ms("PS5DASH_HW_KEEP_MS", 10.0);   /* host tests only */
    g_hang_s = env_ms("PS5DASH_HW_HANG_MS", 2.0);
    memset(g_f, 0, sizeof g_f); memset(g_sent, 0, sizeof g_sent); g_keyed = 0; g_factor = 1; g_name_retry = 0; g_last_mono = 0;
    memset(&g_load, 0, sizeof g_load);
    wipe(1); g_snap = W;
    pthread_mutex_unlock(&g_mu);
    int dirty = 0;
    if (get_file("hw-skip.txt", b, sizeof b))
        for (char *l = b, *e; *l; l = e) {
            e = l + strcspn(l, "\r\n"); if (*e) *e++ = 0;
            int i = f_find(l); if (i >= 0) g_f[i].skip = R_SKIPPED;
        }
    if (get_file("hw-inflight.txt", b, sizeof b)) {
        b[strcspn(b, "\r\n")] = 0; int i = f_find(b);
        if (i >= 0) { g_f[i].skip = R_SKIPPED; dirty = 1; lg("hw: the previous run ended inside %s, it stays off", f_name[i]); }
        put_file("hw-inflight.txt", NULL);
    }
    if (dirty) save_skip();
}
void hwstat_set_enabled(int on) { pthread_mutex_lock(&g_mu); g_enabled = !!on; pthread_cond_broadcast(&g_cv); pthread_mutex_unlock(&g_mu); }
int hwstat_enabled(void) { pthread_mutex_lock(&g_mu); int e = g_enabled; pthread_mutex_unlock(&g_mu); return e; }

/* from the crash signal handler (open/write/close only): the call in flight is not made again on the next start, even
   if it had worked before */
void hwstat_crash_note(void) {
    int f = g_cur;
    if (f < 0 || f >= NF || !g_marker[0]) return;
    int fd = open(g_marker, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    if (write(fd, f_name[f], strlen(f_name[f])) < 0) { /* best effort */ }
    close(fd);
}

/* ---- HTTP ---- */
void hwstat_h_get(http_conn_t *c, const http_req_t *r) {
    (void)r;
    if (!hwstat_enabled()) { http_send_error(c->fd, 404, "hw_disabled"); return; }
    hwstat_touch();
    char *d = hwstat_snapshot();
    if (d) http_send_json(c->fd, 200, d); else http_send_error(c->fd, 500, "oom");
    free(d);
}
void hwstat_h_reset(http_conn_t *c, const http_req_t *r) {
    (void)r;
    if (!hwstat_enabled()) { http_send_error(c->fd, 404, "hw_disabled"); return; }
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < NF; i++) if (!(g_hung && i == g_cur)) memset(&g_f[i], 0, sizeof g_f[i]);   /* a stuck call stays off until it returns */
    g_restart = 1;
    pthread_mutex_unlock(&g_mu);
    save_skip(); put_file("hw-ok.json", NULL);
    lg("hw: switched-off sensors are tried again");
    hwstat_touch();
    http_send_json(c->fd, 200, "{\"ok\":true}");
}
