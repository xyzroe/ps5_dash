/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Step table, result store (saved to disk after every step), crash markers + skip list, HTTP handlers. */
#include "hw.h"
#include "hw_live.h"
#include "../core/log.h"
#include "../core/report.h"
#include "../core/task.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

extern const unsigned char g_hw_js[];
extern const unsigned int g_hw_js_len;

typedef struct {
    const char *id, *title;
    int (*fn)(jbuf_t *);
    int timeout_ms, experimental;
    volatile int busy;
    int status; long ms; char *data;   /* last result (data = JSON, malloc) */
} hw_step_t;

static hw_step_t g_steps[] = {
    { "H1", "sce: температуры, частота, модель", hw_step_sce_basic, 8000, 0, 0, -1, 0, NULL },
    { "H2", "sysctl: полный дамп", hw_step_sysctl_dump, 90000, 0, 0, -1, 0, NULL },
    { "H3", "ЦП: загрузка по ядрам, процессы", hw_step_cpu, 8000, 0, 0, -1, 0, NULL },
    { "H4", "Память (ОЗУ, direct/flexible)", hw_step_mem, 8000, 0, 0, -1, 0, NULL },
    { "H5", "Диски и точки монтирования", hw_step_disks, 15000, 0, 0, -1, 0, NULL },
    { "H6", "Сетевые интерфейсы", hw_step_net, 5000, 0, 0, -1, 0, NULL },
    { "H7", "Датчики/USB/BT из sysctl", hw_step_sysctl_sensors, 60000, 0, 0, -1, 0, NULL },
    { "X1", "ЭКСП: sce вентилятор/мощность/частоты", hw_step_sce_ext, 10000, 1, 0, -1, 0, NULL },
    { "X2", "ЭКСП: NVMe SMART (get log page 0x02)", hw_step_nvme, 10000, 1, 0, -1, 0, NULL },
    /* round 2: everything ps-export-bridge reads, by its methods, plus extras (docs/HW-SOURCES.md) */
    { "H8", "Температуры: CPU + все SoC-сенсоры 0..15", hw_step_temps, 8000, 0, 0, -1, 0, NULL },
    { "H9", "Вентилятор (duty 0..1024 -> %)", hw_step_fan, 5000, 0, 0, -1, 0, NULL },
    { "H10", "Мощность: 8 рельс мВт/мВ/мА", hw_step_power, 5000, 0, 0, -1, 0, NULL },
    { "H11", "Частоты: домены SoC (GPU=20), ядра CPU", hw_step_clocks, 5000, 0, 0, -1, 0, NULL },
    { "H12", "Нагрузка ЦП по idle-потокам (16 линий)", hw_step_cpuload, 10000, 0, 0, -1, 0, NULL },
    { "H13", "Система: версия ПО, ядро, форма, аптайм", hw_step_sysinfo, 5000, 0, 0, -1, 0, NULL },
    { "H14", "Память: direct, swap, wired vm0/vm10", hw_step_mem2, 5000, 0, 0, -1, 0, NULL },
    { "H15", "ICC: питание USB/BD, наработка, циклы", hw_step_icc, 5000, 0, 0, -1, 0, NULL },
    { "H16", "Процессы по имени, игра (title id), хранилище", hw_step_procs2, 15000, 0, 0, -1, 0, NULL },
    { "X3", "ЭКСП: FPS игры (/dev/dce flip counter)", hw_step_fps, 8000, 1, 0, -1, 0, NULL },
    { "X4", "ЭКСП: page tables CPU/GPU (get_page_table_stats)", hw_step_pagetables, 5000, 1, 0, -1, 0, NULL },
    { "X5", "ЭКСП: доп. ICC/kernel геттеры (термо-алерт, причина включения, I/O)", hw_step_extra, 15000, 1, 0, -1, 0, NULL },
};
#define NSTEPS (int)(sizeof g_steps / sizeof *g_steps)

static char g_dir[192] = "./run-data/probe-hw";
static char g_crashed[160];                 /* call that was in flight when the previous run died */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;     /* store + skip list */
static pthread_mutex_t g_run_mu = PTHREAD_MUTEX_INITIALIZER; /* one step at a time */
#define MAXSKIP 32
static char g_skip[MAXSKIP][160];
static int g_nskip;

const char *hw_dir(void) { return g_dir; }

static void path_of(char *out, size_t cap, const char *f) { snprintf(out, cap, "%s/%s", g_dir, f); }

static void load_skip(void) {
    char p[256]; path_of(p, sizeof p, "skip.txt");
    FILE *f = fopen(p, "r");
    g_nskip = 0;
    if (!f) return;
    char line[160];
    while (g_nskip < MAXSKIP && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (*line) snprintf(g_skip[g_nskip++], sizeof g_skip[0], "%s", line);
    }
    fclose(f);
}
static void save_skip(void) {
    char p[256]; path_of(p, sizeof p, "skip.txt");
    FILE *f = fopen(p, "w");
    if (!f) return;
    for (int i = 0; i < g_nskip; i++) fprintf(f, "%s\n", g_skip[i]);
    fclose(f);
}

void hw_init(const char *data_dir) {
    snprintf(g_dir, sizeof g_dir, "%s/probe-hw", data_dir);
    mkdir(data_dir, 0755); mkdir(g_dir, 0755);
    load_skip();
    char p[256]; path_of(p, sizeof p, "inflight.txt");
    FILE *f = fopen(p, "r");
    if (f) {
        if (fgets(g_crashed, sizeof g_crashed, f)) g_crashed[strcspn(g_crashed, "\r\n")] = 0;
        fclose(f);
        unlink(p);
        if (*g_crashed) {
            lg("probe-hw: previous run died during '%s' - added to skip list", g_crashed);
            if (!hw_skipped(g_crashed) && g_nskip < MAXSKIP) snprintf(g_skip[g_nskip++], sizeof g_skip[0], "%s", g_crashed);
            save_skip();
        }
    }
}

int hw_skipped(const char *call) {
    pthread_mutex_lock(&g_mu);
    int r = 0;
    for (int i = 0; i < g_nskip && !r; i++) r = !strcmp(g_skip[i], call);
    pthread_mutex_unlock(&g_mu);
    return r;
}

/* marker on disk BEFORE the call (fsync), so a crash leaves its name behind */
static void write_marker(const char *call) {
    char p[256]; path_of(p, sizeof p, "inflight.txt");
    if (!call) { unlink(p); return; }
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    if (write(fd, call, strlen(call)) < 0) { /* best effort */ }
    fsync(fd); close(fd);
}
static char g_cur[160];
int hw_call_begin(const char *call) {
    if (hw_skipped(call)) { lg("probe-hw: skip %s (crashed before)", call); return 1; }
    if (strncmp(call, "live:", 5)) lg("probe-hw: call %s", call);   /* live calls: every 2 s, not logged */
    pthread_mutex_lock(&g_mu); snprintf(g_cur, sizeof g_cur, "%s", call); pthread_mutex_unlock(&g_mu);
    write_marker(call);
    return 0;
}
void hw_call_end(void) {
    pthread_mutex_lock(&g_mu); g_cur[0] = 0; pthread_mutex_unlock(&g_mu);
    write_marker(NULL);
}
void hw_call_current(char *out, size_t cap) {
    pthread_mutex_lock(&g_mu); snprintf(out, cap, "%s", g_cur); pthread_mutex_unlock(&g_mu);
}
void hw_skip_add(const char *call) {
    if (hw_skipped(call)) return;
    pthread_mutex_lock(&g_mu);
    if (g_nskip < MAXSKIP) snprintf(g_skip[g_nskip++], sizeof g_skip[0], "%s", call);
    pthread_mutex_unlock(&g_mu);
    save_skip();
}

int hw_step_index(const char *id) {
    for (int i = 0; i < NSTEPS; i++) if (!strcmp(g_steps[i].id, id)) return i;
    return -1;
}

/* where each function/source was found (docs/HW-PROBE.md has the details) */
static const char *g_sources[] = {
    "sceKernelGetCpuTemperature(int*), sceKernelGetSocSensorTemperature(int,int*), sceKernelGetCpuFrequency(void)->long, "
    "sceKernelGetHwModelName(char*): ps5-payload-dev/sdk samples/hwinfo/main.c (SDK v0.50 libkernel stubs)",
    "sceKernelGetDirectMemorySize(void)->size_t, sceKernelAvailableFlexibleMemorySize(size_t*), "
    "sceKernelAvailableDirectMemorySize(off_t,off_t,size_t,off_t*,size_t*): OpenOrbis PS4 libkernel.h (same libkernel ABI)",
    "sceKernelGetCurrentFanDuty(uint16_t*,uint64_t*), sceKernelGetSocPowerConsumption(void*), sceKernelGetSocClock(uint32_t*), "
    "sceKernelGetCpuCoreClock(int*), sceKernelGetCpuUsageAll(int*,int*), sceKernelIccGetPowerOperatingTime(uint64_t*), "
    "sceKernelIccGetPowerNumberOfBootShutdown(uint64_t*): community payloads (Marice/ps5-exporter, X1NONs/PrefBar, "
    "strongt1me/ps5-cooling-system-center-pro, aloksaurabh/elf-arsenal) - signatures not official, step X1",
    "sysctl {0,1}/{0,2}/{0,3}/{0,4}: FreeBSD kern_sysctl.c; kern.cp_times, kern.proc (kinfo_proc), vm.stats.vm.*",
    "round 2 (H8-H16, X3-X5): methods studied from corgan2222/ps-export-bridge (GPL-3.0-or-later) and the projects it "
    "cites (drakmor/ps5-hwinfo, drakmor/fan_target, erickdavestech/ps5-hud-dualsense-overlay, porhe911 Common FPS); "
    "own implementation, see docs/HW-SOURCES.md",
    "NVMe NVME_PASSTHROUGH_CMD + GET LOG PAGE 0x02: FreeBSD dev/nvme/nvme.h (SDK include), step X2",
    NULL };

static void step_json(jbuf_t *j, const hw_step_t *s) {
    jb_key(j, s->id); jb_obj_begin(j);
    jb_kv_str(j, "title", s->title);
    jb_kv_bool(j, "experimental", s->experimental);
    jb_kv_str(j, "status", s->status < 0 ? "NOT_RUN" : report_status_name(s->status));
    jb_kv_int(j, "ms", s->ms);
    jb_kv_raw(j, "data", s->data);
    jb_obj_end(j);
}

void hw_report_json(jbuf_t *j) {
    pthread_mutex_lock(&g_mu);
    jb_obj_begin(j);
    jb_kv_int(j, "schema", 2);
    jb_key(j, "live"); hw_live_status_json(j);
    jb_key(j, "steps"); jb_obj_begin(j);
    for (int i = 0; i < NSTEPS; i++) step_json(j, &g_steps[i]);
    jb_obj_end(j);
    jb_kv_str(j, "crashed_last", *g_crashed ? g_crashed : NULL);
    jb_key(j, "skip"); jb_arr_begin(j);
    for (int i = 0; i < g_nskip; i++) { jb_val_comma(j); jb_str(j, g_skip[i]); }
    jb_arr_end(j);
    jb_key(j, "sources"); jb_arr_begin(j);
    for (int i = 0; g_sources[i]; i++) { jb_val_comma(j); jb_str(j, g_sources[i]); }
    jb_arr_end(j);
    jb_obj_end(j);
    pthread_mutex_unlock(&g_mu);
}

static void save_all(const hw_step_t *s) {
    char p[256];
    if (s && s->data) {
        char f[16]; snprintf(f, sizeof f, "%s.json", s->id);
        path_of(p, sizeof p, f);
        FILE *o = fopen(p, "w");
        if (o) { fputs(s->data, o); fclose(o); }
    }
    jbuf_t j; jb_init(&j);
    hw_report_json(&j);
    path_of(p, sizeof p, "hw.json");
    FILE *o = fopen(p, "w");
    if (o && !j.oom) fwrite(j.buf, 1, j.len, o);
    if (o) fclose(o);
    jb_free(&j);
}

static int step_wrap(jbuf_t *j, void *arg) {
    hw_step_t *s = arg;
    int rc = s->fn(j);
    s->busy = 0;
    return rc;
}

static long now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void hw_h_run(http_conn_t *c, const http_req_t *r) {
    char id[8], conf[8] = "";
    if (http_query_get(r->query, "id", id, sizeof id) < 0) { http_send_error(c->fd, 400, "missing_id"); return; }
    int i = hw_step_index(id);
    if (i < 0) { http_send_error(c->fd, 404, "unknown_step"); return; }
    hw_step_t *s = &g_steps[i];
    http_query_get(r->query, "confirm", conf, sizeof conf);
    if (s->experimental && strcmp(conf, "1")) { http_send_error(c->fd, 400, "confirm_required"); return; }
    pthread_mutex_lock(&g_run_mu);
    jbuf_t out; jb_init(&out);
    int st, rc = HW_FAIL;
    long t0 = now_ms();
    if (s->busy) { st = HW_TIMEOUT; jb_puts(&out, "{\"note\":\"previous call still running (hung)\"}"); }
    else {
        s->busy = 1;
        lg("probe-hw: %s start", s->id);
        int tr = task_run_timeout(step_wrap, s, s->timeout_ms, &out, &rc);
        if (tr == 0) st = rc;
        else if (tr == 1) { st = HW_TIMEOUT; jb_printf(&out, "{\"timeout_ms\":%d}", s->timeout_ms); }
        else { s->busy = 0; st = HW_ERROR; jb_puts(&out, "{\"note\":\"thread\"}"); }
        lg("probe-hw: %s -> %s (%ld ms)", s->id, report_status_name(st), now_ms() - t0);
    }
    long ms = now_ms() - t0;
    char *data = (!out.oom && out.buf && json_valid(out.buf, out.len)) ? strdup(out.buf) : NULL;
    if (!data) st = HW_ERROR;
    pthread_mutex_lock(&g_mu);
    free(s->data); s->data = data; s->status = st; s->ms = ms;
    pthread_mutex_unlock(&g_mu);
    save_all(s);
    pthread_mutex_unlock(&g_run_mu);
    jbuf_t resp; jb_init(&resp);
    jb_obj_begin(&resp); jb_kv_str(&resp, "id", s->id); jb_kv_str(&resp, "status", report_status_name(st));
    jb_kv_int(&resp, "ms", ms); jb_kv_raw(&resp, "data", data); jb_obj_end(&resp);
    http_send_json(c->fd, 200, resp.oom ? "{\"error\":\"oom\"}" : resp.buf);
    jb_free(&resp); jb_free(&out);
}

void hw_h_state(http_conn_t *c, const http_req_t *r) {
    (void)r;
    jbuf_t j; jb_init(&j);
    hw_report_json(&j);
    char dv[8]; int dl = http_query_get(r->query, "download", dv, sizeof dv) >= 0;
    if (j.oom) http_send_error(c->fd, 500, "oom");
    else http_send(c->fd, 200, "application/json; charset=utf-8",
                   dl ? "Content-Disposition: attachment; filename=\"probe-hw.json\"\r\n" : NULL, j.buf, j.len);
    jb_free(&j);
}

void hw_h_unskip(http_conn_t *c, const http_req_t *r) {
    (void)r;
    pthread_mutex_lock(&g_mu); g_nskip = 0; pthread_mutex_unlock(&g_mu);
    save_skip();
    http_send_json(c->fd, 200, "{\"ok\":true}");
}

void hw_h_sysctl_txt(http_conn_t *c, const http_req_t *r) {
    (void)r;
    char p[256]; path_of(p, sizeof p, "sysctl.txt");
    FILE *f = fopen(p, "r");
    if (!f) { http_send_error(c->fd, 404, "run_H2_first"); return; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 16 * 1024 * 1024) { fclose(f); http_send_error(c->fd, 500, "too_big"); return; }
    char *b = malloc((size_t)n + 1);
    size_t got = b ? fread(b, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!b) { http_send_error(c->fd, 500, "oom"); return; }
    http_send(c->fd, 200, "text/plain; charset=utf-8",
              "Content-Disposition: attachment; filename=\"sysctl.txt\"\r\n", b, got);
    free(b);
}

void hw_h_page_js(http_conn_t *c, const http_req_t *r) {
    (void)r;
    http_send(c->fd, 200, "application/javascript; charset=utf-8", NULL, g_hw_js, g_hw_js_len);
}
