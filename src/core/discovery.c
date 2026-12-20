/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "discovery.h"
#include "health.h"
#include "jsonp.h"
#include "log.h"
#include "netif.h"
#include "platform.h"
#include "registry.h"
#include "scan.h"
#include "sse.h"
#include "svcprobe.h"
#include "task.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    int port, kind;
    char sig[48], title[128];
    long long first_seen, last_seen;
    int present, fresh;
} dentry_t;

#define MAX_PROCS 256
#define MAX_USER  96

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static dentry_t g_d[DISC_MAX];
static int g_nd;
static const jnode_t *g_sigs;
static char g_dir[192];
static int g_user_ports[MAX_USER], g_nuser, g_excl[CFG_MAX_PORTS], g_nexcl, g_self, g_interval = 60;
static char g_procs[MAX_PROCS][PLAT_COMM_MAX];
static int g_nprocs = -1;
/* scan status */
static int g_running, g_req_full, g_req_quick, g_full_mode, g_done, g_total, g_found, g_new, g_aprime = -1;
static long long g_last_at, g_last_ms, g_progress_ms;
static char g_last_mode[8] = "";
static void (*g_cb)(void), (*g_netif_cb)(void);
static volatile int *g_quit;

void disc_on_change(void (*cb)(void)) { g_cb = cb; }
void disc_on_netif(void (*cb)(void)) { g_netif_cb = cb; }

/* ---- state.json ---- */
static void save_state(void) {
    jbuf_t j; jb_init(&j);
    pthread_mutex_lock(&mu);
    jb_obj_begin(&j); jb_kv_int(&j, "schema_version", 1);
    jb_key(&j, "ports"); jb_obj_begin(&j);
    for (int i = 0; i < g_nd; i++) {
        char k[8]; snprintf(k, sizeof k, "%d", g_d[i].port);
        jb_key(&j, k); jb_obj_begin(&j);
        jb_kv_str(&j, "sig", g_d[i].sig[0] ? g_d[i].sig : NULL);
        jb_kv_int(&j, "kind", g_d[i].kind);
        jb_kv_str(&j, "title", g_d[i].title[0] ? g_d[i].title : NULL);
        jb_kv_int(&j, "since", g_d[i].first_seen); jb_kv_int(&j, "lastSeen", g_d[i].last_seen);
        jb_obj_end(&j);
    }
    jb_obj_end(&j); jb_obj_end(&j);
    pthread_mutex_unlock(&mu);
    char path[256], tmp[264];
    snprintf(path, sizeof path, "%s/state.json", g_dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = j.oom ? NULL : fopen(tmp, "w");
    if (f) {
        int ok = fwrite(j.buf, 1, j.len, f) == j.len;
        ok = !fclose(f) && ok;
        if (!ok || rename(tmp, path)) { unlink(tmp); lg("discovery: state.json not saved"); }
    }
    jb_free(&j);
}

static void load_state(void) {
    char path[256];
    snprintf(path, sizeof path, "%s/state.json", g_dir);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char *b = malloc(65536);
    size_t n = b ? fread(b, 1, 65535, f) : 0;
    fclose(f);
    if (!b) return;
    jnode_t *root = jp_parse(b, n, NULL, 0);
    free(b);
    const jnode_t *ps = jp_get(root, "ports");
    long long now = time(NULL);
    pthread_mutex_lock(&mu);
    for (const jnode_t *e = ps && ps->t == JN_OBJ ? ps->child : NULL; e && g_nd < DISC_MAX; e = e->next) {
        int port = atoi(e->key);
        long long last = (long long)jp_num(e, "lastSeen", 0);
        if (port <= 0 || port > 65535 || now - last > DISC_FORGET_S) continue;
        dentry_t *d = &g_d[g_nd++];
        memset(d, 0, sizeof *d);
        d->port = port; d->kind = (int)jp_num(e, "kind", PR_TCP);
        snprintf(d->sig, sizeof d->sig, "%s", jp_str(e, "sig", ""));
        snprintf(d->title, sizeof d->title, "%s", jp_str(e, "title", ""));
        d->first_seen = (long long)jp_num(e, "since", (double)now); d->last_seen = last;
    }
    int nd = g_nd;
    pthread_mutex_unlock(&mu);
    jp_free(root);
    lg("discovery: %d entries from state.json", nd);
}

void disc_init(const char *data_dir, const void *sigs) {
    snprintf(g_dir, sizeof g_dir, "%s", data_dir);
    g_sigs = sigs;
    pthread_mutex_lock(&mu); g_nd = 0; pthread_mutex_unlock(&mu);
    load_state();
}

void disc_set_user(const cfg_t *c, int self_port) {
    pthread_mutex_lock(&mu);
    g_nuser = 0;
    for (int i = 0; i < c->s.nextra && g_nuser < MAX_USER; i++) g_user_ports[g_nuser++] = c->s.extra_ports[i];
    for (int i = 0; i < c->ntiles && g_nuser < MAX_USER; i++) if (c->tiles[i].check_port > 0) g_user_ports[g_nuser++] = c->tiles[i].check_port;
    g_nexcl = c->s.nexclude;
    memcpy(g_excl, c->s.exclude_ports, sizeof(int) * (size_t)g_nexcl);
    if (self_port > 0) g_self = self_port;
    g_interval = c->s.scan_interval_s >= 10 ? c->s.scan_interval_s : 60;
    pthread_mutex_unlock(&mu);
}

/* ---- scanning ---- */
static void publish_scan(void) {
    jbuf_t j; jb_init(&j);
    disc_scan_json(&j);
    if (!j.oom) sse_publish("scan", j.buf);
    jb_free(&j);
}

static void on_progress(int done, int total, int found, void *arg) {
    long long now = health_now_ms();
    pthread_mutex_lock(&mu);
    g_done = done; g_total = total; g_found = found;
    int pub = now - g_progress_ms >= 400 || done == total;
    if (pub) g_progress_ms = now;
    pthread_mutex_unlock(&mu);
    if (pub) publish_scan();
}

static int excluded(int port) {
    if (port == g_self) return 1;
    for (int i = 0; i < g_nexcl; i++) if (g_excl[i] == port) return 1;
    return 0;
}

static int add_port(int *v, int n, int cap, int port) {
    if (port <= 0 || port > 65535 || n >= cap || excluded(port)) return n;
    for (int i = 0; i < n; i++) if (v[i] == port) return n;
    v[n++] = port;
    return n;
}

typedef struct { int port, kind; char sig[48], title[128]; } ident_t;

/* level C for one open port; procs is a snapshot of process names */
static void identify(int port, const char *const *procs, int nprocs, ident_t *out) {
    memset(out, 0, sizeof *out);
    out->port = port; out->kind = PR_TCP;
    int quiet = probe_port_is_quiet(port) || probe_sig_quiet_port(g_sigs, port);
    const char *paths[4];
    int np = quiet ? 1 : probe_paths_for_port(g_sigs, port, paths, 4);
    if (quiet) paths[0] = "/";
    int best_score = -1;
    for (int i = 0; i < np; i++) {
        probe_res_t r;
        probe_port(port, quiet, paths[i], PROBE_TIMEOUT_MS, &r);
        if (r.kind == PR_CLOSED) { probe_free(&r); break; }
        int sc = 0;
        const jnode_t *s = probe_match(g_sigs, &r, procs, nprocs, &sc);
        if (i == 0) {
            out->kind = r.kind;
            snprintf(out->title, sizeof out->title, "%s", r.kind == PR_BANNER ? r.banner : r.title);
        }
        if (s && sc > best_score) { best_score = sc; snprintf(out->sig, sizeof out->sig, "%s", jp_str(s, "id", "")); }
        int again = r.kind == PR_HTTP;
        probe_free(&r);
        if (!again || quiet) break;
    }
}

/* level A' in a task with a timeout: KERN_PROC_FILEDESC over all processes may be slow or hang on some FW */
static int g_ap_ports[256];
static int ap_task(jbuf_t *j, void *arg) {
    int k = plat_listen_ports(g_ap_ports, 256);
    jb_obj_begin(j); jb_key(j, "ports"); jb_arr_begin(j);
    for (int i = 0; i < k; i++) { jb_val_comma(j); jb_printf(j, "%d", g_ap_ports[i]); }
    jb_arr_end(j); jb_kv_int(j, "n", k); jb_obj_end(j);
    return k < 0;
}
static int g_ap_hung;
static int aprime(int *out, int max) {
    if (g_ap_hung) return -2;
    jbuf_t j; jb_init(&j);
    int rc = 0, tr = task_run_timeout(ap_task, NULL, 3000, &j, &rc), k = -1;
    if (tr == 1) { g_ap_hung = 1; lg("discovery: level A' timed out, disabled until restart"); k = -2; }
    else if (tr == 0 && !j.oom) {
        jnode_t *o = jp_parse(j.buf, j.len, NULL, 0);
        const jnode_t *a = jp_get(o, "ports");
        k = 0;
        for (const jnode_t *x = a ? a->child : NULL; x && k < max; x = x->next) out[k++] = (int)x->n;
        if (jp_num(o, "n", -1) < 0) k = -1;
        jp_free(o);
    }
    jb_free(&j);
    return k;
}

static int run_scan(int full) {
    static int ports[65536];       /* only the scanner thread (or a host test) runs scans */
    static int open_p[DISC_MAX * 2];
    static const char *procv[MAX_PROCS];
    static char procs[MAX_PROCS][PLAT_COMM_MAX];
    long long t0 = health_now_ms();
    int n = 0, nprocs;
    pthread_mutex_lock(&mu);
    g_running = 1; g_full_mode = full; g_done = 0; g_found = 0; g_new = 0;
    nprocs = g_nprocs > 0 ? g_nprocs : 0;
    memcpy(procs, g_procs, sizeof(procs[0]) * (size_t)nprocs);
    if (full) { for (int p = 1; p <= 65535; p++) n = add_port(ports, n, 65536, p); }
    else {
        const jnode_t *s;
        for (s = g_sigs ? g_sigs->child : NULL; s; s = s->next) {
            const jnode_t *ps = jp_get(s, "ports");
            for (const jnode_t *p = ps ? ps->child : NULL; p; p = p->next) n = add_port(ports, n, 65536, (int)jp_num(p, "port", 0));
        }
        for (int i = 0; i < g_nuser; i++) n = add_port(ports, n, 65536, g_user_ports[i]);
        for (int i = 0; i < g_nd; i++) n = add_port(ports, n, 65536, g_d[i].port);
    }
    g_total = n;
    pthread_mutex_unlock(&mu);
    for (int i = 0; i < nprocs; i++) procv[i] = procs[i];
    char flag[256]; struct stat st;
    snprintf(flag, sizeof flag, "%s/discovery-filedesc", g_dir);
    if (!full && !stat(flag, &st)) {          /* level A' (opt-in) */
        static int lp[256];
        int k = aprime(lp, 256);
        pthread_mutex_lock(&mu);
        g_aprime = k;
        for (int i = 0; i < k; i++) n = add_port(ports, n, 65536, lp[i]);
        g_total = n;
        pthread_mutex_unlock(&mu);
    }
    publish_scan();
    int found = full ? scan_ports(ports, n, SCAN_FULL_CONC, SCAN_TIMEOUT_MS, open_p, DISC_MAX * 2, g_quit, on_progress, NULL, 1024, 20)
                     : scan_ports(ports, n, SCAN_QUICK_CONC, SCAN_TIMEOUT_MS, open_p, DISC_MAX * 2, g_quit, on_progress, NULL, 0, 0);
    if (found > DISC_MAX * 2) found = DISC_MAX * 2;
    static ident_t id[DISC_MAX * 2];
    for (int i = 0; i < found; i++) identify(open_p[i], procv, nprocs, &id[i]);
    /* merge */
    long long now = time(NULL);
    int changed = 0, nnew = 0, recognised = 0;
    pthread_mutex_lock(&mu);
    for (int k = 0; k < g_nd; k++) {
        int still = 0;
        for (int i = 0; i < found; i++) if (open_p[i] == g_d[k].port) still = 1;
        /* a quick scan only says something about the ports it tried */
        int tried = full;
        for (int i = 0; !tried && i < n; i++) if (ports[i] == g_d[k].port) tried = 1;
        if (tried && !still && g_d[k].present) { g_d[k].present = 0; changed = 1; }
    }
    for (int i = 0; i < found; i++) {
        if (id[i].sig[0]) recognised++;
        int k, created = 0;
        for (k = 0; k < g_nd && g_d[k].port != id[i].port; k++) {}
        if (k == g_nd) {
            created = 1;
            if (g_nd >= DISC_MAX) continue;
            memset(&g_d[k], 0, sizeof g_d[k]);
            g_d[k].port = id[i].port; g_d[k].first_seen = now; g_d[k].fresh = 1;
            g_nd++; changed = 1; nnew++;
        }
        dentry_t *d = &g_d[k];
        if (strcmp(d->sig, id[i].sig) || d->kind != id[i].kind || !d->present) changed = 1;
        if (!created && strcmp(d->sig, id[i].sig) && id[i].sig[0]) { d->fresh = 1; nnew++; }
        snprintf(d->sig, sizeof d->sig, "%s", id[i].sig);
        snprintf(d->title, sizeof d->title, "%s", id[i].title);
        d->kind = id[i].kind; d->present = 1; d->last_seen = now;
    }
    /* forget old ones */
    for (int k = 0; k < g_nd;) {
        if (!g_d[k].present && now - g_d[k].last_seen > DISC_FORGET_S) { g_d[k] = g_d[--g_nd]; changed = 1; }
        else k++;
    }
    g_running = 0; g_found = found; g_new = nnew; g_last_at = now; g_last_ms = health_now_ms() - t0;
    snprintf(g_last_mode, sizeof g_last_mode, "%s", full ? "full" : "quick");
    pthread_mutex_unlock(&mu);
    lg("discovery: %s scan, %d ports, %d open, %d recognised, %d new, %lld ms", full ? "full" : "quick", n, found, recognised, nnew, health_now_ms() - t0);
    if (changed) { save_state(); registry_bump(); if (g_cb) g_cb(); }
    publish_scan();
    return found;
}

void disc_scan_json(jbuf_t *j) {
    pthread_mutex_lock(&mu);
    jb_obj_begin(j);
    jb_kv_bool(j, "available", 1);
    jb_kv_str(j, "status", g_running ? "running" : "idle");
    jb_kv_str(j, "mode", g_running ? (g_full_mode ? "full" : "quick") : (g_last_mode[0] ? g_last_mode : NULL));
    jb_kv_int(j, "done", g_done); jb_kv_int(j, "total", g_total); jb_kv_int(j, "found", g_found);
    jb_kv_int(j, "new", g_new);
    if (g_last_at) jb_kv_int(j, "lastAt", g_last_at); else jb_kv_raw(j, "lastAt", NULL);
    jb_kv_int(j, "lastMs", g_last_ms);
    jb_kv_int(j, "intervalS", g_interval);
    jb_kv_int(j, "services", g_nd);
    jb_kv_bool(j, "processes", g_nprocs >= 0);
    jb_kv_str(j, "filedesc", g_aprime == -1 ? "off" : g_aprime == -2 ? "timeout" : "on");
    char ip[48]; int real = netif_ip(ip, sizeof ip);
    jb_kv_str(j, "hostIp", ip); jb_kv_bool(j, "network", real);
    jb_obj_end(j);
    pthread_mutex_unlock(&mu);
}

/* ---- tiles ---- */
static const jnode_t *sig_by_id(const char *id) {
    for (const jnode_t *s = g_sigs ? g_sigs->child : NULL; s; s = s->next) if (!strcmp(jp_str(s, "id", ""), id)) return s;
    return NULL;
}

static int sig_lists(const jnode_t *s, int port) {
    const jnode_t *ps = jp_get(s, "ports");
    for (const jnode_t *p = ps ? ps->child : NULL; p; p = p->next) if ((int)jp_num(p, "port", 0) == port) return 1;
    return 0;
}

static int covered(const cfg_t *c, const dentry_t *d) {
    for (int i = 0; i < c->ntiles; i++) {
        if (d->sig[0] && !strcmp(c->tiles[i].sig, d->sig)) return 1;
        cfg_tile_t t; registry_resolve(&c->tiles[i], &t);
        if (t.check_port == d->port) return 1;
    }
    return 0;
}

/* lock held */
static void build(const cfg_t *c, const dentry_t *d, cfg_tile_t *t, disc_meta_t *m, long long now) {
    memset(t, 0, sizeof *t);
    memset(m, 0, sizeof *m);
    m->port = d->port; m->kind = d->kind; m->present = d->present; m->is_new = d->fresh;
    m->first_seen = d->first_seen; m->last_seen = d->last_seen;
    m->inactive = !d->present && now - d->last_seen > DISC_INACTIVE_S;
    snprintf(m->title, sizeof m->title, "%s", d->title);
    const jnode_t *s = d->sig[0] ? sig_by_id(d->sig) : NULL;
    t->order = 1000 + d->port;
    t->check_port = d->port;
    if (s) {
        snprintf(t->id, sizeof t->id, "sig:%.35s", d->sig);
        snprintf(t->sig, sizeof t->sig, "%s", d->sig);
        const jnode_t *http = jp_get(jp_get(s, "match"), "http");
        int is_http = d->kind == PR_HTTP;
        t->check_type = is_http ? CHECK_HTTP : CHECK_TCP;
        snprintf(t->check_path, sizeof t->check_path, "%s", is_http ? jp_str(http, "path", "/") : "");
        if (!sig_lists(s, d->port))   /* found on a port the signature does not list (full scan) */
            snprintf(t->url, sizeof t->url, "%s://{host}:%d/", d->kind == PR_BANNER && !strncmp(d->title, "220", 3) ? "ftp" : "http", d->port);
        /* name/url/icon/pm_id come from the signature through registry_resolve */
    } else {
        m->unknown = 1;
        snprintf(t->id, sizeof t->id, "unk:%d", d->port);
        t->check_type = d->kind == PR_HTTP ? CHECK_HTTP : CHECK_TCP;
        if (d->kind == PR_HTTP) snprintf(t->check_path, sizeof t->check_path, "/");
        if (d->kind == PR_HTTP) snprintf(t->url, sizeof t->url, "http://{host}:%d/", d->port);
        else if (d->kind == PR_BANNER && !strncmp(d->title, "220", 3)) snprintf(t->url, sizeof t->url, "ftp://{host}:%d/", d->port);
        t->hidden = !c->s.show_unknown;
    }
}

int disc_tiles(const cfg_t *c, cfg_tile_t *out, disc_meta_t *meta, int max) {
    int n = 0;
    long long now = time(NULL);
    pthread_mutex_lock(&mu);
    for (int i = 0; i < g_nd && n < max; i++) {
        if (covered(c, &g_d[i])) continue;
        int dup = 0;   /* same signature on two ports: one tile */
        for (int k = 0; k < i; k++) if (g_d[i].sig[0] && !strcmp(g_d[k].sig, g_d[i].sig) && !covered(c, &g_d[k])) dup = 1;
        if (dup) continue;
        build(c, &g_d[i], &out[n], &meta[n], now);
        n++;
    }
    pthread_mutex_unlock(&mu);
    return n;
}

int disc_get(const cfg_t *c, const char *id, cfg_tile_t *out, disc_meta_t *meta) {
    static cfg_tile_t t[DISC_MAX];   /* callers hold the api lock: one at a time */
    static disc_meta_t m[DISC_MAX];
    int n = disc_tiles(c, t, m, DISC_MAX);
    for (int i = 0; i < n; i++) if (!strcmp(t[i].id, id)) { *out = t[i]; if (meta) *meta = m[i]; return 1; }
    return 0;
}

/* ---- thread ---- */
int disc_request_scan(int full) {
    pthread_mutex_lock(&mu);
    int busy = g_running || g_req_full || g_req_quick;
    if (!busy) { if (full) g_req_full = 1; else g_req_quick = 1; }
    pthread_mutex_unlock(&mu);
    return busy ? 1 : 0;
}

static void refresh_procs(void) {
    static char tmp[MAX_PROCS][PLAT_COMM_MAX];
    int n = plat_proclist(tmp, MAX_PROCS);
    pthread_mutex_lock(&mu);
    g_nprocs = n;
    if (n > 0) memcpy(g_procs, tmp, sizeof(tmp[0]) * (size_t)n);
    pthread_mutex_unlock(&mu);
}

int disc_scan_now(int full) { refresh_procs(); return run_scan(full); }

static void *scanner(void *unused) {
    long long last_scan = 0, last_proc = 0, last_if = 0;
    netif_refresh();
    while (!*g_quit) {
        long long now = health_now_ms();
        if (now - last_if >= DISC_NETIF_S * 1000) {
            last_if = now;
            if (netif_refresh()) { registry_bump(); if (g_netif_cb) g_netif_cb(); pthread_mutex_lock(&mu); g_req_quick = 1; pthread_mutex_unlock(&mu); }
        }
        if (now - last_proc >= DISC_PROC_S * 1000) { last_proc = now; refresh_procs(); }
        pthread_mutex_lock(&mu);
        int full = g_req_full, quick = g_req_quick || !last_scan || now - last_scan >= (long long)g_interval * 1000;
        g_req_full = 0; g_req_quick = 0;
        if (full || quick) g_running = 1;
        pthread_mutex_unlock(&mu);
        if (full || quick) { run_scan(full); last_scan = health_now_ms(); }
        for (int i = 0; i < 10 && !*g_quit; i++) {
            struct timespec ts = { 0, 100 * 1000000L };
            nanosleep(&ts, NULL);
            pthread_mutex_lock(&mu); int req = g_req_full || g_req_quick; pthread_mutex_unlock(&mu);
            if (req) break;
        }
    }
    return NULL;
}

int disc_start(volatile int *quit) {
    g_quit = quit;
    pthread_t t; pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 256 * 1024);
    int rc = pthread_create(&t, &a, scanner, NULL);
    if (!rc) pthread_detach(t);
    pthread_attr_destroy(&a);
    return rc ? -1 : 0;
}
