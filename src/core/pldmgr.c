/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "pldmgr.h"
#include "hostaddr.h"
#include "jsonp.h"
#include "log.h"
#include "netclient.h"
#include "sse.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define PM_CACHE      64
#define PM_TASKS      8
#define PM_INFO_EVERY (10 * 60)    /* s */
#define PM_BODY_CAP   (16 * 1024)
#define T_INFO        5000
#define T_STATUS      20000
#define T_REFRESH     90000
#define T_LAUNCH      30000
#define T_UPDATE      180000      /* PM downloads from the internet: >= 120 s (plan) */
#define LAUNCH_GRACE  20          /* s: hide "launch" after a successful launch until health sees the service */

static long long mono_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- tiny HTTP client to <ip>:<port> (no body); tick(arg, elapsed_s) about every 2 s while waiting ---- */
typedef void (*tick_fn)(void *arg, int elapsed_s);
static int wait_fd(int fd, short ev, long long deadline, long long start, tick_fn tick, void *arg, long long *last_tick) {
    for (;;) {
        long long now = mono_ms(), left = deadline - now;
        if (left <= 0) return -2;
        if (tick && now - *last_tick >= 2000) { *last_tick = now; tick(arg, (int)((now - start) / 1000)); }
        struct pollfd pf = { fd, ev, 0 };
        int pr = poll(&pf, 1, (int)(left < 1000 ? left : 1000));
        if (pr > 0) return 0;
        if (pr < 0 && errno != EINTR) return -1;
    }
}

static int pm_http(const char *ip, int port, const char *method, const char *path, int timeout_ms,
                   char *body, size_t cap, tick_fn tick, void *arg) {
    if (cap) body[0] = 0;
    long long start = mono_ms(), deadline = start + timeout_ms, last = start;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons((unsigned short)port);
    int rc = -1;
    char *raw = NULL;
    if (inet_pton(AF_INET, ip, &a.sin_addr) != 1) goto out;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) && errno != EINPROGRESS) goto out;
    if ((rc = wait_fd(fd, POLLOUT, deadline, start, tick, arg, &last))) goto out;
    rc = -1;
    int err = 0; socklen_t el = sizeof err;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) || err) goto out;
    char req[512];
    /* no Origin/Referer; Host = the interface address PM is reached on */
    int n = snprintf(req, sizeof req, "%s %s HTTP/1.1\r\nHost: %s:%d\r\nX-PLDMGR-Request: 1\r\nUser-Agent: ps5-dash\r\n"
                     "Content-Length: 0\r\nConnection: close\r\n\r\n", method, path, ip, port);
    if (n < 0 || (size_t)n >= sizeof req) { rc = -3; goto out; }
    for (int off = 0; off < n;) {
        if ((rc = wait_fd(fd, POLLOUT, deadline, start, tick, arg, &last))) goto out;
        ssize_t w = send(fd, req + off, (size_t)(n - off), 0);
        if (w < 0) { if (errno == EAGAIN || errno == EINTR) continue; rc = -1; goto out; }
        off += (int)w;
    }
    size_t rcap = PM_BODY_CAP + 2048, got = 0;
    raw = malloc(rcap + 1);
    if (!raw) { rc = -3; goto out; }
    for (;;) {
        if ((rc = wait_fd(fd, POLLIN, deadline, start, tick, arg, &last))) goto out;
        ssize_t r = recv(fd, raw + got, rcap - got, 0);
        if (r < 0) { if (errno == EAGAIN || errno == EINTR) continue; break; }
        if (r == 0) break;
        got += (size_t)r;
        if (got == rcap) break;
    }
    raw[got] = 0;
    const char *b = NULL;
    rc = net_http_split(raw, got, &b);
    if (rc > 0 && cap) snprintf(body, cap, "%s", b);
out:
    free(raw);
    close(fd);
    return rc;
}

/* ---- pure helpers ---- */
void pldmgr_urlenc(const char *in, char *out, size_t cap) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (; *in && o + 4 < cap; in++) {
        unsigned char c = (unsigned char)*in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    if (cap) out[o] = 0;
}

void pldmgr_parse_error(const char *body, char *code, size_t cap) {
    code[0] = 0;
    jnode_t *n = jp_parse(body, strlen(body), NULL, 0);
    if (n && !jp_bool(n, "ok", 1)) snprintf(code, cap, "%s", jp_str(n, "error", "internal_error"));
    jp_free(n);
}

int pldmgr_parse_info(const char *body, char *version, size_t vcap, int *api, int *enabled) {
    jnode_t *n = jp_parse(body, strlen(body), NULL, 0);
    int rc = -1;
    if (n && n->t == JN_OBJ && jp_bool(n, "ok", 0)) {
        snprintf(version, vcap, "%s", jp_str(n, "version", ""));
        *api = (int)jp_num(n, "api", 0);
        *enabled = jp_bool(n, "enabled", 1);
        rc = 0;
    }
    jp_free(n);
    return rc;
}

int pldmgr_parse_status(const char *body, pm_status_t *st) {
    jnode_t *n = jp_parse(body, strlen(body), NULL, 0);
    st->installed = 0; st->nslots = 0; st->error[0] = 0;
    if (!n || n->t != JN_OBJ) { snprintf(st->error, sizeof st->error, "bad_reply"); jp_free(n); return -1; }
    if (!jp_bool(n, "ok", 0)) { snprintf(st->error, sizeof st->error, "%s", jp_str(n, "error", "internal_error")); jp_free(n); return -1; }
    st->installed = jp_bool(n, "installed", 0);
    const jnode_t *sl = jp_get(n, "slots");
    for (int i = 0; sl && sl->t == JN_ARR && i < sl->count && st->nslots < PM_MAX_SLOTS; i++) {
        const jnode_t *s = jp_at(sl, i);
        if (!s || s->t != JN_OBJ) continue;
        pm_slot_t *p = &st->slots[st->nslots++];
        snprintf(p->slot, sizeof p->slot, "%s", jp_str(s, "slot", ""));
        snprintf(p->kind, sizeof p->kind, "%s", jp_str(s, "kind", ""));
        snprintf(p->installed_version, sizeof p->installed_version, "%s", jp_str(s, "installed_version", ""));
        snprintf(p->latest_version, sizeof p->latest_version, "%s", jp_str(s, "latest_version", ""));
        snprintf(p->reason, sizeof p->reason, "%s", jp_str(s, "reason", ""));
        p->update_available = jp_bool(s, "update_available", 0);
        p->updatable = jp_bool(s, "updatable", 0);
        p->stale = jp_bool(s, "stale", 0);
    }
    jp_free(n);
    return 0;
}

/* ---- state ---- */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static volatile int *g_quit;
static pldmgr_ids_fn g_ids;
static void (*g_change)(void);
static int g_port = PM_PORT_DEFAULT;
static struct {
    int checked;              /* info answered at least once (or failed) */
    int reachable, api, enabled;
    char version[24], error[24], ip[48];
    time_t checked_at, refreshed_at;
    int refreshing;
} g_pm;
static pm_status_t g_cache[PM_CACHE];
static int g_ncache;
static int g_kick, g_want_refresh;
static struct { int used, running; char task[16], tile[40], pm_id[PM_ID_MAX], action[8], slot[96]; time_t done_at; } g_task[PM_TASKS];
static unsigned g_task_seq;
static struct { char pm_id[PM_ID_MAX]; time_t at; } g_launched[PM_TASKS];

static void changed(void) { if (g_change) g_change(); }
void pldmgr_on_change(void (*cb)(void)) { g_change = cb; }
void pldmgr_kick(void) { pthread_mutex_lock(&g_mu); g_kick = 1; pthread_cond_signal(&g_cv); pthread_mutex_unlock(&g_mu); }

static pm_status_t *cache_find(const char *id) {   /* lock held */
    for (int i = 0; i < g_ncache; i++) if (!strcmp(g_cache[i].id, id)) return &g_cache[i];
    return NULL;
}

/* usable = PM answered, API level >= 1 and enabled; else the error code for 503 */
static const char *api_unusable(void) {   /* lock held */
    if (!g_pm.reachable) return "pm_unavailable";
    if (g_pm.api < 1) return "pm_too_old";
    if (!g_pm.enabled) return "pm_api_disabled";
    return NULL;
}

static void fetch_info(void) {
    char ip[48], body[1024], ver[24] = "";
    hostaddr_ip(ip, sizeof ip);
    int api = 0, en = 0;
    int st = pm_http(ip, g_port, "GET", "/api/v1/info", T_INFO, body, sizeof body, NULL, NULL);
    int ok = st == 200 && !pldmgr_parse_info(body, ver, sizeof ver, &api, &en);
    pthread_mutex_lock(&g_mu);
    int was = g_pm.reachable * 4 + g_pm.enabled * 2 + (g_pm.api >= 1);
    g_pm.checked = 1; g_pm.checked_at = time(NULL);
    snprintf(g_pm.ip, sizeof g_pm.ip, "%s", ip);
    g_pm.reachable = ok;
    if (ok) { g_pm.api = api; g_pm.enabled = en; snprintf(g_pm.version, sizeof g_pm.version, "%s", ver); g_pm.error[0] = 0; }
    else {
        g_pm.api = 0; g_pm.enabled = 0; g_pm.version[0] = 0;
        snprintf(g_pm.error, sizeof g_pm.error, "%s", st == -1 ? "connect_failed" : st == -2 ? "timeout" :
                 st == 404 ? "not_found" : "bad_reply");
    }
    int now = g_pm.reachable * 4 + g_pm.enabled * 2 + (g_pm.api >= 1);
    pthread_mutex_unlock(&g_mu);
    if (was != now) lg("pldmgr: %s:%d %s (api %d, enabled %d, %s)", ip, g_port, ok ? "available" : "unavailable", api, en, ok ? ver : g_pm.error);
    changed();
}

static void fetch_status(const char *id, int refresh) {
    char ip[48], enc[3 * PM_ID_MAX + 1], path[256];
    char *body = malloc(PM_BODY_CAP);
    if (!body) return;
    hostaddr_ip(ip, sizeof ip);
    pldmgr_urlenc(id, enc, sizeof enc);
    snprintf(path, sizeof path, "/api/v1/status?id=%s%s", enc, refresh ? "&refresh=1" : "");
    pm_status_t st; memset(&st, 0, sizeof st);
    snprintf(st.id, sizeof st.id, "%s", id);
    st.http = pm_http(ip, g_port, "GET", path, refresh ? T_REFRESH : T_STATUS, body, PM_BODY_CAP, NULL, NULL);
    if (st.http > 0) { if (!pldmgr_parse_status(body, &st)) st.fetched = 1; }
    else snprintf(st.error, sizeof st.error, "%s", st.http == -2 ? "timeout" : "connect_failed");
    free(body);
    pthread_mutex_lock(&g_mu);
    pm_status_t *c = cache_find(id);
    if (!c && g_ncache < PM_CACHE) c = &g_cache[g_ncache++];
    if (c) {
        int keep = c->fetched && !st.fetched;   /* transient failure: keep the last good answer, note the error */
        if (keep) { snprintf(c->error, sizeof c->error, "%s", st.error); c->http = st.http; }
        else *c = st;
        if (!strcmp(st.error, "api_disabled")) g_pm.enabled = 0;
    }
    pthread_mutex_unlock(&g_mu);
}

/* status of every watched id; drops cache entries no tile refers to any more */
static void fetch_all(int refresh) {
    char (*ids)[PM_ID_MAX] = calloc(PM_CACHE, PM_ID_MAX);
    if (!ids) return;
    int n = g_ids ? g_ids(ids, PM_CACHE) : 0;
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < g_ncache;) {
        int used = 0;
        for (int k = 0; k < n && !used; k++) used = !strcmp(ids[k], g_cache[i].id);
        if (used) i++; else g_cache[i] = g_cache[--g_ncache];
    }
    int usable = !api_unusable();
    if (refresh) { g_pm.refreshing = 1; }
    pthread_mutex_unlock(&g_mu);
    if (refresh) changed();
    for (int k = 0; k < n && usable && !*g_quit; k++) {
        fetch_status(ids[k], refresh);
    }
    pthread_mutex_lock(&g_mu);
    if (refresh) { g_pm.refreshing = 0; g_pm.refreshed_at = time(NULL); }
    pthread_mutex_unlock(&g_mu);
    free(ids);
    changed();
}

static void *pm_thread(void *arg) {
    (void)arg;
    time_t next_info = 0;
    while (!*g_quit) {
        time_t now = time(NULL);
        pthread_mutex_lock(&g_mu);
        int refresh = g_want_refresh, kick = g_kick;
        g_want_refresh = 0; g_kick = 0;
        pthread_mutex_unlock(&g_mu);
        if (refresh || now >= next_info) {
            fetch_info();
            next_info = time(NULL) + PM_INFO_EVERY;
            fetch_all(refresh);
        } else if (kick) fetch_all(0);
        pthread_mutex_lock(&g_mu);
        if (!g_want_refresh && !g_kick && !*g_quit) {
            struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 1;
            pthread_cond_timedwait(&g_cv, &g_mu, &ts);
        }
        pthread_mutex_unlock(&g_mu);
    }
    return NULL;
}

int pldmgr_start(volatile int *quit, pldmgr_ids_fn ids, int port) {
    g_quit = quit; g_ids = ids;
    const char *env = getenv("PS5DASH_PM_PORT");   /* host tests only */
    if (env && atoi(env) > 0) port = atoi(env);
    g_port = port > 0 ? port : PM_PORT_DEFAULT;
    pthread_t th; pthread_attr_t at;
    pthread_attr_init(&at); pthread_attr_setstacksize(&at, 128 * 1024);
    int rc = pthread_create(&th, &at, pm_thread, NULL);
    pthread_attr_destroy(&at);
    if (rc) return -1;
    pthread_detach(th);
    return 0;
}

int pldmgr_refresh(void) {
    pthread_mutex_lock(&g_mu);
    int busy = g_pm.refreshing || g_want_refresh;
    if (!busy) { g_want_refresh = 1; pthread_cond_signal(&g_cv); }
    pthread_mutex_unlock(&g_mu);
    return busy ? 409 : 202;
}

/* ---- JSON for GET state ---- */
static int recently_launched(const char *id) {   /* lock held */
    time_t now = time(NULL);
    for (int i = 0; i < PM_TASKS; i++)
        if (g_launched[i].pm_id[0] && !strcmp(g_launched[i].pm_id, id) && now - g_launched[i].at < LAUNCH_GRACE) return 1;
    return 0;
}
static int task_running_for(const char *pm_id) {   /* lock held */
    for (int i = 0; i < PM_TASKS; i++) if (g_task[i].used && g_task[i].running && !strcmp(g_task[i].pm_id, pm_id)) return i;
    return -1;
}

void pldmgr_state_json(jbuf_t *j) {
    pthread_mutex_lock(&g_mu);
    const char *why = api_unusable();
    jb_obj_begin(j);
    jb_kv_bool(j, "checked", g_pm.checked);
    jb_kv_bool(j, "available", g_pm.checked && !why);
    jb_kv_bool(j, "reachable", g_pm.reachable);
    jb_kv_bool(j, "enabled", g_pm.enabled);
    jb_kv_int(j, "api", g_pm.api);
    jb_kv_str(j, "version", g_pm.version[0] ? g_pm.version : NULL);
    jb_kv_str(j, "error", g_pm.checked && why ? why : NULL);
    jb_kv_str(j, "detail", g_pm.error[0] ? g_pm.error : NULL);
    jb_kv_str(j, "host", g_pm.ip[0] ? g_pm.ip : NULL);
    jb_kv_int(j, "port", g_port);
    jb_kv_int(j, "checked_at", (long long)g_pm.checked_at);
    jb_kv_int(j, "refreshed_at", (long long)g_pm.refreshed_at);
    jb_kv_bool(j, "refreshing", g_pm.refreshing);
    jb_kv_int(j, "watched", g_ncache);
    jb_key(j, "tasks"); jb_arr_begin(j);
    for (int i = 0; i < PM_TASKS; i++) {
        if (!g_task[i].used || !g_task[i].running) continue;
        jb_val_comma(j); jb_obj_begin(j);
        jb_kv_str(j, "id", g_task[i].task); jb_kv_str(j, "tile", g_task[i].tile); jb_kv_str(j, "action", g_task[i].action);
        jb_obj_end(j);
    }
    jb_arr_end(j);
    jb_obj_end(j);
    pthread_mutex_unlock(&g_mu);
}

void pldmgr_tile_json(jbuf_t *j, const char *pm_id, int online, int *launch, int *update) {
    *launch = *update = 0;
    if (!pm_id || !pm_id[0]) { jb_raw(j, "null", 4); return; }
    pthread_mutex_lock(&g_mu);
    const pm_status_t *c = cache_find(pm_id);
    int usable = !api_unusable();
    int t = task_running_for(pm_id);
    jb_obj_begin(j);
    jb_kv_str(j, "id", pm_id);
    jb_kv_bool(j, "known", c && c->fetched);
    jb_kv_bool(j, "installed", c && c->installed);
    jb_kv_str(j, "error", c && c->error[0] ? c->error : NULL);
    jb_kv_str(j, "task", t >= 0 ? g_task[t].action : NULL);
    int upd = 0, stale = 0;
    const char *iv = NULL, *lv = NULL;
    jb_key(j, "slots"); jb_arr_begin(j);
    for (int i = 0; c && i < c->nslots; i++) {
        const pm_slot_t *s = &c->slots[i];
        if (s->update_available && s->updatable) upd = 1;
        stale |= s->stale;
        if (!iv && s->installed_version[0]) { iv = s->installed_version; lv = s->latest_version[0] ? s->latest_version : NULL; }
        jb_val_comma(j); jb_obj_begin(j);
        jb_kv_str(j, "slot", s->slot); jb_kv_str(j, "kind", s->kind);
        jb_kv_str(j, "installed_version", s->installed_version);
        jb_kv_str(j, "latest_version", s->latest_version[0] ? s->latest_version : NULL);
        jb_kv_bool(j, "update_available", s->update_available); jb_kv_bool(j, "updatable", s->updatable);
        jb_kv_str(j, "reason", s->reason[0] ? s->reason : NULL); jb_kv_bool(j, "stale", s->stale);
        jb_obj_end(j);
    }
    jb_arr_end(j);
    jb_kv_str(j, "installed_version", iv);
    jb_kv_str(j, "latest_version", lv);
    jb_kv_bool(j, "update_available", upd);
    jb_kv_bool(j, "stale", stale);
    jb_obj_end(j);
    if (usable && c && c->installed && t < 0) {
        *launch = !online && !recently_launched(pm_id);   /* owner decision: hidden while the service runs */
        *update = upd;
    }
    pthread_mutex_unlock(&g_mu);
}

/* ---- tasks ---- */
typedef struct { int idx; long long last; } task_arg_t;

static void task_event(int idx, const char *status, int elapsed, const char *code, const char *extra_json) {
    jbuf_t j; jb_init(&j);
    pthread_mutex_lock(&g_mu);
    jb_obj_begin(&j);
    jb_kv_str(&j, "id", g_task[idx].task); jb_kv_str(&j, "tile", g_task[idx].tile);
    jb_kv_str(&j, "pm_id", g_task[idx].pm_id); jb_kv_str(&j, "action", g_task[idx].action);
    pthread_mutex_unlock(&g_mu);
    jb_kv_str(&j, "status", status); jb_kv_int(&j, "elapsed_s", elapsed);
    jb_kv_str(&j, "code", code);
    if (extra_json && *extra_json) { jb_puts(&j, ","); jb_puts(&j, extra_json); }
    jb_obj_end(&j);
    if (!j.oom) sse_publish("task", j.buf);
    jb_free(&j);
}

static void task_tick(void *arg, int elapsed) { task_arg_t *a = arg; task_event(a->idx, "running", elapsed, NULL, NULL); }

static void *task_thread(void *arg) {
    task_arg_t *a = arg;
    int idx = a->idx;
    char ip[48], enc[300], path[400], action[8], pm_id[PM_ID_MAX];
    char *body = malloc(PM_BODY_CAP);
    pthread_mutex_lock(&g_mu);
    snprintf(action, sizeof action, "%s", g_task[idx].action);
    snprintf(pm_id, sizeof pm_id, "%s", g_task[idx].pm_id);
    if (g_task[idx].slot[0]) { pldmgr_urlenc(g_task[idx].slot, enc, sizeof enc); snprintf(path, sizeof path, "/api/v1/%s?slot=%s", action, enc); }
    else { pldmgr_urlenc(pm_id, enc, sizeof enc); snprintf(path, sizeof path, "/api/v1/%s?id=%s", action, enc); }
    pthread_mutex_unlock(&g_mu);
    hostaddr_ip(ip, sizeof ip);
    long long t0 = mono_ms();
    int is_up = !strcmp(action, "update");
    lg("pldmgr: %s %s", action, path);
    int st = body ? pm_http(ip, g_port, "POST", path, is_up ? T_UPDATE : T_LAUNCH, body, PM_BODY_CAP, task_tick, a) : -3;
    int el = (int)((mono_ms() - t0) / 1000);
    char code[24] = "", extra[256] = "";
    jnode_t *n = st > 0 && body ? jp_parse(body, strlen(body), NULL, 0) : NULL;
    int ok = n && n->t == JN_OBJ && jp_bool(n, "ok", 0);
    if (ok && is_up) {
        jbuf_t x; jb_init(&x); x.need_comma = 0;
        jb_kv_bool(&x, "updated", jp_bool(n, "updated", 0));
        jb_kv_str(&x, "version", jp_str(n, "version", "")); jb_kv_str(&x, "previous_version", jp_str(n, "previous_version", ""));
        if (!x.oom) snprintf(extra, sizeof extra, "%s", x.buf);
        jb_free(&x);
    } else if (ok) {
        jbuf_t x; jb_init(&x); jb_kv_str(&x, "version", jp_str(n, "version", ""));
        if (!x.oom) snprintf(extra, sizeof extra, "%s", x.buf);
        jb_free(&x);
    } else if (n) snprintf(code, sizeof code, "%s", jp_str(n, "error", "internal_error"));
    else snprintf(code, sizeof code, "%s", st == -2 ? "pm_timeout" : st == -1 ? "pm_unavailable" : "pm_bad_reply");
    jp_free(n);
    free(body);
    lg("pldmgr: %s %s -> %d %s (%d s)", action, pm_id, st, ok ? "ok" : code, el);
    pthread_mutex_lock(&g_mu);
    g_task[idx].running = 0; g_task[idx].done_at = time(NULL);
    if (ok && !is_up) {
        int k = 0;
        for (int i = 0; i < PM_TASKS; i++) if (g_launched[i].at < g_launched[k].at) k = i;
        snprintf(g_launched[k].pm_id, sizeof g_launched[k].pm_id, "%s", pm_id); g_launched[k].at = time(NULL);
    }
    if (!strcmp(code, "api_disabled")) g_pm.enabled = 0;
    pthread_mutex_unlock(&g_mu);
    task_event(idx, ok ? "done" : "error", el, ok ? NULL : code, extra);
    fetch_status(pm_id, 0);     /* versions/slots after the action */
    changed();
    pthread_mutex_lock(&g_mu); g_task[idx].used = 0; pthread_mutex_unlock(&g_mu);
    free(a);
    return NULL;
}

int pldmgr_action(const char *tile_id, const char *pm_id, int online, const char *action, const char *slot,
                  char *task_id, size_t cap, const char **err) {
    int is_up = !strcmp(action, "update");
    if (!pm_id || !pm_id[0]) { *err = "no_pm_id"; return 409; }
    if (slot && strlen(slot) >= sizeof g_task[0].slot) { *err = "bad_slot"; return 400; }
    pthread_mutex_lock(&g_mu);
    const char *why = g_pm.checked ? api_unusable() : "pm_unavailable";
    const pm_status_t *c = cache_find(pm_id);
    int code = 202, idx = -1;
    *err = NULL;
    if (why) { *err = why; code = 503; }
    else if (task_running_for(pm_id) >= 0) { *err = "busy"; code = 409; }
    else if (!c || !c->fetched) { *err = "pm_status_unknown"; code = 409; }
    else if (!c->installed) { *err = "not_installed"; code = 409; }
    else if (!is_up && online) { *err = "already_running"; code = 409; }
    else {
        int upd = 0, found = !slot || !slot[0];
        for (int i = 0; i < c->nslots; i++) {
            if (slot && slot[0] && !strcmp(slot, c->slots[i].slot)) { found = 1; if (c->slots[i].update_available && c->slots[i].updatable) upd = 1; }
            else if ((!slot || !slot[0]) && c->slots[i].update_available && c->slots[i].updatable) upd = 1;
        }
        if (!found) { *err = "bad_slot"; code = 400; }
        else if (is_up && !upd) { *err = "no_update"; code = 409; }
        else if ((!slot || !slot[0]) && c->nslots > 1) { *err = "ambiguous_slot"; code = 409; }
    }
    if (code == 202) {
        for (int i = 0; i < PM_TASKS && idx < 0; i++) if (!g_task[i].used) idx = i;
        if (idx < 0) { *err = "busy"; code = 409; }
    }
    if (code == 202) {
        g_task[idx].used = 1; g_task[idx].running = 1;
        snprintf(g_task[idx].task, sizeof g_task[idx].task, "t%u", ++g_task_seq);
        snprintf(g_task[idx].tile, sizeof g_task[idx].tile, "%s", tile_id);
        snprintf(g_task[idx].pm_id, sizeof g_task[idx].pm_id, "%s", pm_id);
        snprintf(g_task[idx].action, sizeof g_task[idx].action, "%s", is_up ? "update" : "launch");
        snprintf(g_task[idx].slot, sizeof g_task[idx].slot, "%s", slot ? slot : "");
        snprintf(task_id, cap, "%s", g_task[idx].task);
    }
    pthread_mutex_unlock(&g_mu);
    if (code != 202) return code;
    task_arg_t *a = malloc(sizeof *a);
    task_event(idx, "running", 0, NULL, NULL);   /* before the thread can publish its result */
    pthread_t th; pthread_attr_t at;
    pthread_attr_init(&at); pthread_attr_setstacksize(&at, 128 * 1024);
    int rc = a ? (a->idx = idx, a->last = 0, pthread_create(&th, &at, task_thread, a)) : -1;
    pthread_attr_destroy(&at);
    if (rc) {
        free(a);
        pthread_mutex_lock(&g_mu); g_task[idx].used = 0; g_task[idx].running = 0; pthread_mutex_unlock(&g_mu);
        *err = "task_failed"; return 503;
    }
    pthread_detach(th);
    changed();
    return 202;
}
