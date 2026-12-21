/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Live sampler: only runs while the /probe page asks for it (or a recording is active), every 2 s. Each sce call is
   wrapped in the crash marker ("live:<fn>"); the whole sample runs in a worker with a 4 s timeout; a hang stops live
   mode and puts the hung call on the skip list. Recording appends CSV rows to <data>/probe-hw/series.csv. */
#include "hw.h"
#include "hw_live.h"
#include "../core/log.h"
#include "../core/task.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

const hw_sensor_ops_t *hw_sensor_ops;

static double mono_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

/* call guard: skipped if the live name or the plain step name crashed before */
static int go(const char *fn) {
    char k[96]; snprintf(k, sizeof k, "live:%s", fn);
    if (hw_skipped(fn) || hw_skipped(k)) return 0;
    return !hw_call_begin(k);
}
#define CALL(fn, expr) (go(fn) ? ((rc = (expr)), hw_call_end(), 1) : 0)

static int g_fps_on;
void hw_live_sample(hw_sample_t *s, hw_load_state_t *ls, uint64_t *fprev, double *fat) {
    const hw_sensor_ops_t *o = hw_sensor_ops;
    hw_sample_clear(s);
    s->t = (double)time(NULL);
    if (!o) return;
    int rc, v;
    if (o->cpu_temp && CALL("sceKernelGetCpuTemperature", o->cpu_temp(&v)) && !rc && HW_TEMP_OK(v)) s->cpu_c = v;
    if (o->soc_temp)
        for (int i = 0; i < 16; i++) {
            char n[48]; snprintf(n, sizeof n, "sceKernelGetSocSensorTemperature(%d)", i);
            v = -1000;
            if (CALL(n, o->soc_temp(i, &v)) && !rc && HW_TEMP_OK(v)) s->soc_c[i] = v;
        }
    uint16_t duty = 0xffff;
    if (o->fan && CALL("sceKernelGetCurrentFanDuty", o->fan(&duty)) && !rc) s->fan = hw_fan_ratio(duty);
    static uint32_t pw[32];
    memset(pw, 0, sizeof pw);
    hw_power_t p;
    if (o->power && CALL("sceKernelGetSocPowerConsumption", o->power(pw)) && !rc && hw_power_decode(pw, 32, &p)) {
        s->power_w = p.total_w;
        if (p.valid[0]) s->gpu_w = p.mw[0] / 1000.0;
    }
    static uint32_t clk[64];
    memset(clk, 0, sizeof clk);
    if (o->soc_clock && CALL("sceKernelGetSocClock", o->soc_clock(clk)) && !rc && hw_mhz_ok(clk[HW_SOC_GPU])) s->gpu_mhz = (int)clk[HW_SOC_GPU];
    static int cc[32];
    memset(cc, 0, sizeof cc);
    if (o->core_clock && CALL("sceKernelGetCpuCoreClock", o->core_clock(cc)) && !rc && hw_mhz_ok(cc[0])) s->cpu_mhz = cc[0];
    static hw_thread_time_t *tt;
    if (!tt) tt = calloc(HW_MAXTHREADS + 64, sizeof *tt);
    int n = HW_MAXTHREADS;
    if (tt && o->cpu_usage && CALL("sceKernelGetCpuUsage", o->cpu_usage(tt, &n)) && !rc && n > 0 && n <= HW_MAXTHREADS) {
        if (hw_load_update(ls, tt, n, mono_s(), o->thread_name, NULL) > 0) {
            s->load = hw_load_avg(ls);
            for (int l = 0; l < HW_LANES; l++) if (ls->have[l]) s->core[l] = ls->load[l];
        }
    }
    uint64_t fc = 0;
    if (g_fps_on && o->flips && CALL("dce_flip_counter", o->flips(&fc))) {
        double at = mono_s();
        if (!rc) { s->fps = hw_fps_calc(*fprev, *fat, fc, at); *fprev = fc; *fat = at; }
        else *fat = 0;
    }
}

/* ---- control ---- */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_started, g_hung;
static double g_live_until, g_rec_until;
static char g_note[160];

static int sample_task(jbuf_t *j, void *arg) {
    static hw_load_state_t ls; static uint64_t fprev; static double fat;
    (void)j;
    hw_live_sample((hw_sample_t *)arg, &ls, &fprev, &fat);
    return 0;
}
static void append_csv(const hw_sample_t *s) {
    char p[256]; snprintf(p, sizeof p, "%s/series.csv", hw_dir());
    struct stat st; int fresh = stat(p, &st) != 0 || st.st_size == 0;
    FILE *f = fopen(p, "a");
    if (!f) return;
    char line[1024];
    if (fresh) { hw_csv_header(line, sizeof line); fputs(line, f); }
    hw_csv_row(s, line, sizeof line); fputs(line, f);
    fclose(f);
}
static void *loop(void *u) {
    (void)u;
    for (;;) {
        pthread_mutex_lock(&g_mu);
        double now = mono_s();
        int run = !g_hung && (now < g_live_until || now < g_rec_until);
        int rec = now < g_rec_until;
        pthread_mutex_unlock(&g_mu);
        if (!run) { sleep(1); continue; }
        hw_sample_t s; jbuf_t o; jb_init(&o); int rc = 0;
        int tr = task_run_timeout(sample_task, &s, 4000, &o, &rc);
        jb_free(&o);
        if (tr == 1) {
            char cur[160]; hw_call_current(cur, sizeof cur);
            pthread_mutex_lock(&g_mu);
            g_hung = 1; snprintf(g_note, sizeof g_note, "hung in %s - live stopped, call skipped", *cur ? cur : "?");
            pthread_mutex_unlock(&g_mu);
            if (*cur) hw_skip_add(cur);
            lg("probe-hw: live %s", g_note);
            continue;
        }
        if (tr == 0) { hw_ring_push(&s); if (rec) append_csv(&s); }
        double left = 2.0 - (mono_s() - now);
        if (left > 0) usleep((useconds_t)(left * 1e6));
    }
    return NULL;
}
void hw_live_init(void) {}
static void ensure_thread(void) {
    if (g_started) return;
    pthread_t t;
    if (pthread_create(&t, NULL, loop, NULL) == 0) { pthread_detach(t); g_started = 1; }
}
int hw_live_set(int on, int minutes) {
    if (minutes <= 0) minutes = 10;
    if (minutes > 60) minutes = 60;
    pthread_mutex_lock(&g_mu);
    g_live_until = on ? mono_s() + minutes * 60.0 : 0;
    if (on) { g_hung = 0; g_note[0] = 0; }
    ensure_thread();
    pthread_mutex_unlock(&g_mu);
    return 0;
}
int hw_record_start(int minutes) {
    if (minutes <= 0 || minutes > 240) return -1;
    pthread_mutex_lock(&g_mu);
    g_rec_until = mono_s() + minutes * 60.0; g_hung = 0; g_note[0] = 0;
    ensure_thread();
    pthread_mutex_unlock(&g_mu);
    lg("probe-hw: recording %d min to %s/series.csv", minutes, hw_dir());
    return 0;
}
void hw_live_status_json(jbuf_t *j) {
    pthread_mutex_lock(&g_mu);
    double now = mono_s();
    jb_obj_begin(j);
    jb_kv_int(j, "live_left_s", g_live_until > now ? (long long)(g_live_until - now) : 0);
    jb_kv_int(j, "record_left_s", g_rec_until > now ? (long long)(g_rec_until - now) : 0);
    jb_kv_bool(j, "fps", g_fps_on);
    jb_kv_bool(j, "hung", g_hung);
    jb_kv_str(j, "note", *g_note ? g_note : NULL);
    jb_kv_bool(j, "ops", hw_sensor_ops != NULL);
    jb_obj_end(j);
    pthread_mutex_unlock(&g_mu);
}

void hw_h_live(http_conn_t *c, const http_req_t *r) {
    char v[24] = "";
    unsigned long since = 0;
    if (http_query_get(r->query, "since", v, sizeof v) >= 0) since = strtoul(v, NULL, 10);
    unsigned long seq = hw_ring_seq();
    int cnt = hw_ring_count();
    unsigned long first = seq - (unsigned long)cnt;
    if (since < first) since = first;
    jbuf_t j; jb_init(&j);
    jb_obj_begin(&j);
    jb_key(&j, "seq"); jb_printf(&j, "%lu", seq); j.need_comma = 1;
    jb_key(&j, "status"); hw_live_status_json(&j);
    jb_key(&j, "samples"); jb_arr_begin(&j);
    for (unsigned long k = since; k < seq; k++) {
        hw_sample_t s;
        if (hw_ring_get((int)(k - first), &s)) break;
        jb_val_comma(&j); hw_sample_json(&j, &s);
    }
    jb_arr_end(&j);
    jb_obj_end(&j);
    if (j.oom) http_send_error(c->fd, 500, "oom"); else http_send_json(c->fd, 200, j.buf);
    jb_free(&j);
}
void hw_h_live_ctl(http_conn_t *c, const http_req_t *r) {
    char on[8] = "", mn[8] = "", rec[8] = "", fps[8] = "";
    http_query_get(r->query, "on", on, sizeof on);
    http_query_get(r->query, "min", mn, sizeof mn);
    http_query_get(r->query, "fps", fps, sizeof fps);
    if (*fps) { pthread_mutex_lock(&g_mu); g_fps_on = !strcmp(fps, "1"); pthread_mutex_unlock(&g_mu); }
    if (http_query_get(r->query, "record", rec, sizeof rec) >= 0) {
        if (hw_record_start(atoi(rec))) { http_send_error(c->fd, 400, "bad_minutes"); return; }
    } else if (*on) hw_live_set(!strcmp(on, "1"), atoi(mn));
    jbuf_t j; jb_init(&j); hw_live_status_json(&j);
    http_send_json(c->fd, 200, j.oom ? "{}" : j.buf);
    jb_free(&j);
}
void hw_h_series_csv(http_conn_t *c, const http_req_t *r) {
    char f[4] = "";
    http_query_get(r->query, "file", f, sizeof f);
    const char *disp = "Content-Disposition: attachment; filename=\"probe-hw-series.csv\"\r\n";
    if (!strcmp(f, "1")) {
        char p[256]; snprintf(p, sizeof p, "%s/series.csv", hw_dir());
        FILE *fp = fopen(p, "r");
        if (!fp) { http_send_error(c->fd, 404, "no_recording"); return; }
        fseek(fp, 0, SEEK_END); long n = ftell(fp); fseek(fp, 0, SEEK_SET);
        if (n < 0 || n > 32 * 1024 * 1024) { fclose(fp); http_send_error(c->fd, 500, "too_big"); return; }
        char *b = malloc((size_t)n + 1);
        size_t got = b ? fread(b, 1, (size_t)n, fp) : 0;
        fclose(fp);
        if (!b) { http_send_error(c->fd, 500, "oom"); return; }
        http_send(c->fd, 200, "text/csv; charset=utf-8", disp, b, got);
        free(b);
        return;
    }
    int cnt = hw_ring_count();
    size_t cap = (size_t)(cnt + 2) * 400 + 512, n;
    char *b = malloc(cap);
    if (!b) { http_send_error(c->fd, 500, "oom"); return; }
    n = hw_csv_header(b, cap);
    for (int i = 0; i < cnt; i++) { hw_sample_t s; if (!hw_ring_get(i, &s)) n += hw_csv_row(&s, b + n, cap - n); }
    http_send(c->fd, 200, "text/csv; charset=utf-8", disp, b, n);
    free(b);
}
