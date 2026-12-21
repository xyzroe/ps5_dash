/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "probe.h"
#include "hw.h"
#include "hw_live.h"
#include "../core/json.h"
#include "../core/log.h"
#include "../core/netclient.h"
#include "../core/platform.h"
#include "../core/report.h"
#include "../core/task.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

extern const unsigned char g_probe_html[];
extern const unsigned int g_probe_html_len;

static int g_port;
static volatile int *g_quit;
static const char *g_version = "?";
static time_t g_start;

static long mono_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- S8: Payload Manager API, read-only (info + status) ---- */
#define PM_PORT 8084
static void pm_call(jbuf_t *j, const char *key, const char *path, int *ok) {
    char *body = malloc(16384);
    if (!body) return;
    long t0 = mono_ms();
    int st = net_http_req("GET", PM_PORT, path, NULL, 2500, body, 16384);
    jb_key(j, key); jb_obj_begin(j);
    jb_kv_str(j, "path", path);
    jb_kv_int(j, "http", st);
    jb_kv_int(j, "ms", mono_ms() - t0);
    if (st > 0 && json_valid(body, strlen(body))) jb_kv_raw(j, "body", body);
    else jb_kv_str(j, "body", st > 0 ? body : NULL);
    jb_obj_end(j);
    if (st == 200) (*ok)++;
    free(body);
}
static char g_pm_id[64] = "ps5-dash";
static int spike_pm(jbuf_t *j) {
    int ok = 0;
    char path[128];
    jb_obj_begin(j);
    pm_call(j, "info", "/api/v1/info", &ok);
    snprintf(path, sizeof path, "/api/v1/status?id=%s", g_pm_id);
    pm_call(j, "status", path, &ok);
    jb_obj_end(j);
    return ok ? SPIKE_PASS : SPIKE_FAIL;
}

/* ---- spike table ---- */
static char g_sc_action[16] = "status";
static int sp_s1(jbuf_t *j, void *a) { (void)a; return plat_spike_proclist(j); }
static int sp_s2a(jbuf_t *j, void *a) { (void)a; return plat_spike_filedesc_sockets(j); }
static int sp_s2b(jbuf_t *j, void *a) { (void)a; return plat_spike_pcblist(j); }
static int sp_s6(jbuf_t *j, void *a) { (void)a; return plat_spike_shortcut(g_sc_action, g_port, j); }
static int sp_s8(jbuf_t *j, void *a) { (void)a; return spike_pm(j); }

typedef struct {
    const char *id;
    task_fn_t fn;
    int timeout_ms;
    volatile int busy;      /* set while a call runs (also while an abandoned, hung call runs) */
} spike_t;

static spike_t g_spikes[] = {
    { "S1",  sp_s1,  5000,  0 },
    { "S2a", sp_s2a, 8000,  0 },
    { "S2b", sp_s2b, 5000,  0 },
    { "S6",  sp_s6,  15000, 0 },
    { "S8",  sp_s8,  7000,  0 },
};
#define NSPIKES (sizeof g_spikes / sizeof *g_spikes)

int probe_spike_index(const char *id) {
    for (size_t i = 0; i < NSPIKES; i++) if (!strcmp(g_spikes[i].id, id)) return (int)i;
    return -1;
}

/* runs inside the task thread: clears busy when the call really returns */
static int spike_wrap(jbuf_t *j, void *arg) {
    spike_t *s = arg;
    int rc = s->fn(j, NULL);
    s->busy = 0;
    return rc;
}

static pthread_mutex_t g_run_mu = PTHREAD_MUTEX_INITIALIZER;   /* one spike at a time; S6 args are global */

static void h_run(http_conn_t *c, const http_req_t *r) {
    char id[16], arg[64];
    if (http_query_get(r->query, "id", id, sizeof id) < 0) { http_send_error(c->fd, 400, "missing_id"); return; }
    int idx = probe_spike_index(id);
    if (idx < 0) { http_send_error(c->fd, 404, "unknown_spike"); return; }
    spike_t *s = &g_spikes[idx];
    pthread_mutex_lock(&g_run_mu);
    if (!strcmp(s->id, "S6")) {
        if (http_query_get(r->query, "action", arg, sizeof arg) < 0) snprintf(arg, sizeof arg, "status");
        if (strcmp(arg, "status") && strcmp(arg, "create") && strcmp(arg, "open") && strcmp(arg, "remove")) {
            pthread_mutex_unlock(&g_run_mu); http_send_error(c->fd, 400, "bad_action"); return;
        }
        snprintf(g_sc_action, sizeof g_sc_action, "%s", arg);
    }
    if (!strcmp(s->id, "S8") && http_query_get(r->query, "pm_id", arg, sizeof arg) > 0) {
        int ok = 1;
        for (char *p = arg; *p; p++) if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_')) ok = 0;
        if (ok) snprintf(g_pm_id, sizeof g_pm_id, "%s", arg);
    }
    /* report key: S6 results are stored per action (S6.create, S6.open, ...) */
    char key[32];
    if (!strcmp(s->id, "S6")) snprintf(key, sizeof key, "S6.%s", g_sc_action);
    else snprintf(key, sizeof key, "%s", s->id);

    jbuf_t out; jb_init(&out);
    int rc = SPIKE_FAIL, st;
    long t0 = mono_ms();
    if (s->busy) {
        st = REPORT_TIMEOUT;
        jb_puts(&out, "{\"note\":\"previous call still running (hung)\"}");
    } else {
        s->busy = 1;
        lg("probe: %s start", key);
        int tr = task_run_timeout(spike_wrap, s, s->timeout_ms, &out, &rc);
        if (tr == 0) st = rc;
        else if (tr == 1) { st = REPORT_TIMEOUT; jb_printf(&out, "{\"timeout_ms\":%d}", s->timeout_ms); }
        else { s->busy = 0; st = REPORT_ERROR; jb_puts(&out, "{\"note\":\"thread\"}"); }
        lg("probe: %s -> %s (%ld ms)", key, report_status_name(st), mono_ms() - t0);
    }
    long ms = mono_ms() - t0;
    pthread_mutex_unlock(&g_run_mu);
    report_set(key, st, ms, out.oom ? NULL : out.buf);
    jbuf_t resp; jb_init(&resp);
    report_item_json(&resp, key, st, ms, out.oom ? NULL : out.buf);
    http_send_json(c->fd, 200, resp.oom ? "{\"error\":\"oom\"}" : resp.buf);
    jb_free(&resp); jb_free(&out);
}

static void h_client(http_conn_t *c, const http_req_t *r) {
    char slot[8] = "";
    http_query_get(r->query, "slot", slot, sizeof slot);
    if (report_set_client(!strcmp(slot, "ps5") ? 0 : 1, r->body, r->body_len)) { http_send_error(c->fd, 400, "invalid_json"); return; }
    http_send_json(c->fd, 200, "{\"ok\":true}");
}

static void h_reset(http_conn_t *c, const http_req_t *r) {
    (void)r; report_reset();
    http_send_json(c->fd, 200, "{\"ok\":true}");
}

static void build_full(jbuf_t *j) {
    jbuf_t si; jb_init(&si);
    plat_sysinfo(&si);
    report_build(j, g_version, g_port, si.buf, 1);
    jb_free(&si);
    /* hardware section (hw_core.c): splice ,"hw":{...} before the closing brace */
    if (!j->oom && j->len && j->buf[j->len - 1] == '}') {
        j->len--; j->buf[j->len] = 0;
        jb_puts(j, ",\"hw\":"); hw_report_json(j); jb_puts(j, "}");
    }
}

static void h_report(http_conn_t *c, const http_req_t *r) {
    (void)r;
    jbuf_t j; jb_init(&j);
    build_full(&j);
    if (j.oom) { http_send_error(c->fd, 500, "oom"); jb_free(&j); return; }
    char path[160];
    snprintf(path, sizeof path, "%s/probe-report.json", plat_data_dir());
    FILE *f = fopen(path, "w");
    if (f) { fwrite(j.buf, 1, j.len, f); fclose(f); }
    int dl = http_query_get(r->query, "download", path, sizeof path) >= 0;
    http_send(c->fd, 200, "application/json; charset=utf-8",
              dl ? "Content-Disposition: attachment; filename=\"probe-report.json\"\r\n" : NULL, j.buf, j.len);
    jb_free(&j);
}

static void h_page(http_conn_t *c, const http_req_t *r) {
    (void)r;
    http_send(c->fd, 200, "text/html; charset=utf-8", NULL, g_probe_html, g_probe_html_len);
}

/* ---- S5: SSE tick every 2 s, until the client goes away or we quit ---- */
static pthread_mutex_t g_sse_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_sse_clients;
static void h_events(http_conn_t *c, const http_req_t *r) {
    (void)r;
    pthread_mutex_lock(&g_sse_mu);
    int full = g_sse_clients >= 4;
    if (!full) g_sse_clients++;
    pthread_mutex_unlock(&g_sse_mu);
    if (full) { http_send_error(c->fd, 503, "sse_busy"); return; }
    static const char hdr[] = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-cache\r\n"
                              "X-PS5Dash: 1\r\nConnection: close\r\n\r\nretry: 3000\n\n";
    if (!http_write_all(c->fd, hdr, sizeof hdr - 1)) {
        for (unsigned long n = 1; !*g_quit; n++) {
            char ev[160];
            int len = snprintf(ev, sizeof ev, "id: %lu\nevent: tick\ndata: {\"n\":%lu,\"uptime\":%ld}\n\n",
                               n, n, (long)(time(NULL) - g_start));
            if (http_write_all(c->fd, ev, (size_t)len)) break;
            for (int i = 0; i < 20 && !*g_quit; i++) usleep(100000);
        }
    }
    pthread_mutex_lock(&g_sse_mu); g_sse_clients--; pthread_mutex_unlock(&g_sse_mu);
}

const http_route_t probe_routes[] = {
    { "GET",  "/probe",            h_page },
    { "GET",  "/probe/",           h_page },
    { "POST", "/probe/api/run",    h_run },
    { "POST", "/probe/api/client", h_client },
    { "POST", "/probe/api/reset",  h_reset },
    { "GET",  "/probe/api/events", h_events },
    { "GET",  "/probe/report.json", h_report },
    { "GET",  "/probe/hw.js",          hw_h_page_js },
    { "POST", "/probe/hw/api/run",     hw_h_run },
    { "GET",  "/probe/hw/api/state",   hw_h_state },
    { "POST", "/probe/hw/api/unskip",  hw_h_unskip },
    { "GET",  "/probe/hw/sysctl.txt",  hw_h_sysctl_txt },
    { "GET",  "/probe/hw/api/live",    hw_h_live },
    { "POST", "/probe/hw/api/live",    hw_h_live_ctl },
    { "GET",  "/probe/hw/series.csv",  hw_h_series_csv },
};
const size_t probe_nroutes = sizeof probe_routes / sizeof *probe_routes;

void probe_init(int port, volatile int *quit, const char *version) {
    g_port = port; g_quit = quit; g_version = version; g_start = time(NULL);
    hw_init(plat_data_dir());
}
