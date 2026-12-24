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
    char sig[48], title[128], guess[48];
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
static int g_running, g_req_full, g_req_quick, g_full_mode, g_done, g_total, g_found, g_new;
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
        if (g_d[i].guess[0]) jb_kv_str(&j, "guess", g_d[i].guess);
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
        if (port <= 0 || port > 65535 || now - last > DISC_FORGET_S || probe_port_is_never(port)) continue;
        if (disc_ignored_port(port, PR_TCP, jp_str(e, "sig", ""))) continue;   /* stale unk:1000x from older versions */
        dentry_t *d = &g_d[g_nd++];
        memset(d, 0, sizeof *d);
        d->port = port; d->kind = (int)jp_num(e, "kind", PR_TCP);
        snprintf(d->sig, sizeof d->sig, "%s", jp_str(e, "sig", ""));
        snprintf(d->title, sizeof d->title, "%s", jp_str(e, "title", ""));
        snprintf(d->guess, sizeof d->guess, "%s", jp_str(e, "guess", ""));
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

static int id_port(const char *id);
void disc_set_user(const cfg_t *c, int self_port) {
    pthread_mutex_lock(&mu);
    g_nuser = 0;
    for (int i = 0; i < c->s.nextra && g_nuser < MAX_USER; i++) g_user_ports[g_nuser++] = c->s.extra_ports[i];
    for (int i = 0; i < c->ntiles && g_nuser < MAX_USER; i++) {
        int p = c->tiles[i].check_port > 0 ? c->tiles[i].check_port : id_port(c->tiles[i].id);
        if (p > 0) g_user_ports[g_nuser++] = p;
    }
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
    if (port == g_self || probe_port_is_never(port)) return 1;
    for (int i = 0; i < g_nexcl; i++) if (g_excl[i] == port) return 1;
    return 0;
}

static int add_port(int *v, int n, int cap, int port) {
    if (port <= 0 || port > 65535 || n >= cap || excluded(port)) return n;
    for (int i = 0; i < n; i++) if (v[i] == port) return n;
    v[n++] = port;
    return n;
}

typedef struct { int port, kind, skip; char sig[48], title[128], guess[48]; } ident_t;

/* A page without a usable title: ask a few common endpoints once (not on every scan) and remember the name. */
#define DEEP_MAX 64
static struct { int port, status; char server[48], name[96], sig[48]; } g_deep[DEEP_MAX];
static int g_ndeep, g_deep_next;
static pthread_mutex_t deep_mu = PTHREAD_MUTEX_INITIALIZER;

static void identify_deep(const probe_res_t *root, const char *const *procs, int nprocs, ident_t *out) {
    static const char *const paths[] = { "/api", "/metrics", "/status", "/health" };
    char name[96] = "", sig[48] = "", srv[48];
    snprintf(srv, sizeof srv, "%.47s", root->server);
    pthread_mutex_lock(&deep_mu);
    int k, hit = 0;
    for (k = 0; k < g_ndeep; k++) if (g_deep[k].port == root->port) break;
    if (k < g_ndeep && g_deep[k].status == root->status && !strcmp(g_deep[k].server, srv)) {
        hit = 1;
        snprintf(name, sizeof name, "%s", g_deep[k].name); snprintf(sig, sizeof sig, "%s", g_deep[k].sig);
    }
    pthread_mutex_unlock(&deep_mu);
    if (!hit) {
        for (size_t i = 0; i < sizeof paths / sizeof *paths && !name[0] && !sig[0]; i++) {
            probe_res_t r;
            if (probe_http(root->port, paths[i], PROBE_TIMEOUT_MS, &r) != PR_HTTP) { probe_free(&r); break; }
            const jnode_t *s = probe_match(g_sigs, &r, procs, nprocs, NULL);
            if (s) snprintf(sig, sizeof sig, "%s", jp_str(s, "id", ""));
            else if (r.status == 200) { r.server[0] = 0; probe_autoname(&r, name, sizeof name); }
            probe_free(&r);
        }
        pthread_mutex_lock(&deep_mu);
        for (k = 0; k < g_ndeep; k++) if (g_deep[k].port == root->port) break;
        if (k == g_ndeep) { if (g_ndeep < DEEP_MAX) g_ndeep++; else k = g_deep_next++ % DEEP_MAX; }
        g_deep[k].port = root->port; g_deep[k].status = root->status;
        snprintf(g_deep[k].server, sizeof g_deep[k].server, "%s", srv);
        snprintf(g_deep[k].name, sizeof g_deep[k].name, "%s", name); snprintf(g_deep[k].sig, sizeof g_deep[k].sig, "%s", sig);
        pthread_mutex_unlock(&deep_mu);
    }
    if (sig[0]) snprintf(out->sig, sizeof out->sig, "%s", sig);
    else if (name[0]) snprintf(out->title, sizeof out->title, "%s", name);
}

/* level C for one open port; procs is a snapshot of process names */
static void identify(int port, const char *const *procs, int nprocs, ident_t *out) {
    memset(out, 0, sizeof *out);
    out->port = port; out->kind = PR_TCP;
    int quiet = probe_port_is_quiet(port) || probe_sig_quiet_port(g_sigs, port);
    const char *paths[6];
    int np = quiet ? 1 : probe_paths_for_port(g_sigs, port, paths, 6);
    if (quiet) paths[0] = "/";
    int best = -1, bg = -1;
    probe_res_t root; memset(&root, 0, sizeof root);
    for (int i = 0; i < np; i++) {
        probe_res_t r;
        if (i == 0) probe_port(port, quiet, paths[i], PROBE_TIMEOUT_MS, &r);
        else probe_http(port, paths[i], PROBE_TIMEOUT_MS, &r);
        if (r.kind == PR_CLOSED) { probe_free(&r); break; }
        int sc = 0;
        const jnode_t *s = probe_match(g_sigs, &r, procs, nprocs, &sc);
        if (s && sc > best) { best = sc; snprintf(out->sig, sizeof out->sig, "%s", jp_str(s, "id", "")); }
        const jnode_t *g = s ? NULL : probe_match_level(g_sigs, &r, procs, nprocs, PM_MAYBE, &sc);
        if (g && sc > bg) { bg = sc; snprintf(out->guess, sizeof out->guess, "%s", jp_str(g, "id", "")); }
        int again = r.kind == PR_HTTP && !quiet;
        if (i == 0) {
            out->kind = r.kind;
            /* our own copies answer with X-PS5Dash (http.c): never an "unknown service" */
            if (r.kind == PR_HTTP && probe_header(&r, "X-PS5Dash", NULL, 0)) { snprintf(out->sig, sizeof out->sig, "%s", DISC_SELF_SIG); again = 0; }
            if (!probe_autoname(&r, out->title, sizeof out->title)) snprintf(out->title, sizeof out->title, "%s", r.kind == PR_BANNER ? r.banner : r.title);
            root = r;                    /* takes over the body */
        } else probe_free(&r);
        if (!again || out->sig[0]) break;
    }
    /* nothing but a Server header or an error page: one round of common endpoints (not on a page that wants a login) */
    if (!out->sig[0] && out->kind == PR_HTTP && root.status != 401 && root.status != 403 &&
        (!root.title[0] || strcmp(root.title, out->title)) && (!out->title[0] || !strcmp(out->title, root.server) || !strcmp(out->title, root.title)))
        identify_deep(&root, procs, nprocs, out);
    if (out->sig[0]) out->guess[0] = 0;
    probe_free(&root);
}

/* ports that are never shown as unknown: silent sockets in our own range (stale listeners of old copies), the
   BitTorrent peer ports of Transmission (41800 / 51413: second ports of the Transmission tile, not services) */
int disc_ignored_port(int port, int kind, const char *sig) {
    if (sig[0]) return 0;
    if (port >= DISC_OWN_FIRST && port <= DISC_OWN_LAST && kind != PR_HTTP) return 1;
    if ((port == 51413 || port == 41800) && kind != PR_HTTP) return 1;
    return 0;
}

/* level C for all open ports, DISC_ID_WORKERS at a time (each port costs up to banner + HTTP timeout) */
typedef struct { const int *ports; int n, next; ident_t *out; const char *const *procs; int nprocs; pthread_mutex_t mu; } idjob_t;
static void *id_worker(void *arg) {
    idjob_t *j = arg;
    for (;;) {
        pthread_mutex_lock(&j->mu);
        int i = j->next < j->n ? j->next++ : -1;
        pthread_mutex_unlock(&j->mu);
        if (i < 0) return NULL;
        identify(j->ports[i], j->procs, j->nprocs, &j->out[i]);
        j->out[i].skip = disc_ignored_port(j->out[i].port, j->out[i].kind, j->out[i].sig);
    }
}
static void identify_all(const int *ports, int n, const char *const *procs, int nprocs, ident_t *out) {
    idjob_t j = { ports, n, 0, out, procs, nprocs, PTHREAD_MUTEX_INITIALIZER };
    pthread_t th[DISC_ID_WORKERS];
    int nt = 0;
    pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 128 * 1024);
    for (int k = 1; k < DISC_ID_WORKERS && k < n; k++) if (!pthread_create(&th[nt], &a, id_worker, &j)) nt++;
    pthread_attr_destroy(&a);
    id_worker(&j);                       /* this thread works too (and alone if no thread could start) */
    for (int k = 0; k < nt; k++) pthread_join(th[k], NULL);
}

/* level A' (listening ports per process, KERN_PROC_FILEDESC) was REJECTED on 12.60: S2a FAIL (sysctl error for 99 of
   101 processes, no sockets), S2b pcblist ENOENT (docs/probe-12.60.json). The probe keeps the spike as a recorded result. */

static int run_scan(int full) {
    static int ports[65536];       /* only the scanner thread (or a host test) runs scans */
    static int open_p[DISC_MAX * 2];
    static const char *procv[MAX_PROCS];
    static char procs[MAX_PROCS][PLAT_COMM_MAX];
    long long t0 = health_now_ms();
    int n = 0, nprocs;
    /* 12.60 log: after a Wi-Fi drop the loopback fallback was scanned and loopback-only listeners (unk:10101)
       became "found" tiles. Without a real interface nothing is scanned and nothing is marked absent. */
    if (netif_is_fallback()) { lg("discovery: no network (loopback fallback), %s scan skipped", full ? "full" : "quick"); return 0; }
    pthread_mutex_lock(&mu);
    g_running = 1; g_full_mode = full; g_done = 0; g_found = 0; g_new = 0;
    nprocs = g_nprocs > 0 ? g_nprocs : 0;
    memcpy(procs, g_procs, sizeof(procs[0]) * (size_t)nprocs);
    if (full) { for (int p = 1; p <= 65535; p++) n = add_port(ports, n, 65536, p); }
    else {
        const jnode_t *s;
        for (s = g_sigs ? g_sigs->child : NULL; s; s = s->next) {
            const jnode_t *ps = jp_get(s, "ports");
            for (const jnode_t *p = ps ? ps->child : NULL; p; p = p->next)
                if (strcmp(jp_str(p, "proto", "tcp"), "udp")) n = add_port(ports, n, 65536, (int)jp_num(p, "port", 0));
        }
        for (int i = 0; i < g_nuser; i++) n = add_port(ports, n, 65536, g_user_ports[i]);
        for (int i = 0; i < g_nd; i++) n = add_port(ports, n, 65536, g_d[i].port);
    }
    g_total = n;
    pthread_mutex_unlock(&mu);
    for (int i = 0; i < nprocs; i++) procv[i] = procs[i];
    publish_scan();
    int found = full ? scan_ports(ports, n, SCAN_FULL_CONC, SCAN_TIMEOUT_MS, open_p, DISC_MAX * 2, g_quit, on_progress, NULL, 1024, 20)
                     : scan_ports(ports, n, SCAN_QUICK_CONC, SCAN_TIMEOUT_MS, open_p, DISC_MAX * 2, g_quit, on_progress, NULL, 0, 0);
    if (found > DISC_MAX * 2) found = DISC_MAX * 2;
    static ident_t id[DISC_MAX * 2];
    identify_all(open_p, found, procv, nprocs, id);
    /* merge */
    long long now = time(NULL);
    int changed = 0, nnew = 0, recognised = 0;
    pthread_mutex_lock(&mu);
    for (int k = 0; k < g_nd; k++) {
        int still = 0;
        for (int i = 0; i < found; i++) if (open_p[i] == g_d[k].port && !id[i].skip) still = 1;
        /* a quick scan only says something about the ports it tried */
        int tried = full;
        for (int i = 0; !tried && i < n; i++) if (ports[i] == g_d[k].port) tried = 1;
        if (tried && !still && g_d[k].present) { g_d[k].present = 0; changed = 1; }
    }
    int skipped = 0;
    for (int i = 0; i < found; i++) {
        if (id[i].skip) { skipped++; continue; }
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
        if (strcmp(d->guess, id[i].guess) || (!id[i].sig[0] && strcmp(d->title, id[i].title))) changed = 1;
        snprintf(d->title, sizeof d->title, "%s", id[i].title);
        snprintf(d->guess, sizeof d->guess, "%s", id[i].guess);
        d->kind = id[i].kind; d->present = 1; d->last_seen = now;
    }
    /* forget old ones */
    for (int k = 0; k < g_nd;) {
        if ((!g_d[k].present && now - g_d[k].last_seen > DISC_FORGET_S) || disc_ignored_port(g_d[k].port, g_d[k].present ? g_d[k].kind : PR_TCP, g_d[k].sig)) { g_d[k] = g_d[--g_nd]; changed = 1; }
        else k++;
    }
    g_running = 0; g_found = found; g_new = nnew; g_last_at = now; g_last_ms = health_now_ms() - t0;
    snprintf(g_last_mode, sizeof g_last_mode, "%s", full ? "full" : "quick");
    pthread_mutex_unlock(&mu);
    if (full || nnew || changed) lg("discovery: %s scan, %d ports, %d open, %d recognised, %d ignored, %d new, %lld ms", full ? "full" : "quick", n, found, recognised, skipped, nnew, health_now_ms() - t0);
    else lg_limited("discovery: quiet quick scan", 1, 600, "discovery: quick scan, %d ports, %d open, %d recognised, nothing new, %lld ms (repeats are logged every 10 min)", n, found, recognised, health_now_ms() - t0);
    if (changed) { save_state(); registry_bump(); if (g_cb) g_cb(); }
    for (int i = 0; i < found; i++) registry_port_open(open_p[i]);   /* offline tiles on open ports: check now */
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

/* first present child port entry etc.: position of the port in the signature, 99 = not listed (found by title) */
static int sig_index(const jnode_t *s, int port) { int i = 99; return probe_sig_port(s, port, &i) ? i : 99; }

static const char *scheme_of(const dentry_t *d) {
    return d->kind == PR_HTTP ? "http" : d->kind == PR_BANNER && !strncmp(d->title, "FTP", 3) ? "ftp" : NULL;
}

static void child_url(const jnode_t *pe, const dentry_t *d, char *out, size_t cap) {
    const char *sc = scheme_of(d);
    out[0] = 0;
    if (sc) snprintf(out, cap, "%s://{host}:%d%s", sc, d->port, jp_str(pe, "path", "/"));
}

/* lock held */
static void build(const dentry_t *d, cfg_tile_t *t, disc_meta_t *m, long long now) {
    memset(t, 0, sizeof *t);
    memset(m, 0, sizeof *m);
    m->port = d->port; m->kind = d->kind; m->present = d->present; m->is_new = d->fresh;
    m->first_seen = d->first_seen; m->last_seen = d->last_seen;
    m->inactive = !d->present && now - d->last_seen > DISC_INACTIVE_S;
    snprintf(m->title, sizeof m->title, "%s", d->title);
    snprintf(m->guess, sizeof m->guess, "%s", d->guess);
    int self = !strcmp(d->sig, DISC_SELF_SIG);
    const jnode_t *s = d->sig[0] && !self ? sig_by_id(d->sig) : NULL;
    t->order = 1000 + d->port;
    t->check_port = d->port;
    if (self) {
        m->self = 1;
        snprintf(t->id, sizeof t->id, "self:%d", d->port);
        snprintf(t->name, sizeof t->name, "{\"en\":\"ps5-dash (other copy :%d)\",\"ru\":\"ps5-dash (другая копия :%d)\"}", d->port, d->port);
        snprintf(t->url, sizeof t->url, "http://{host}:%d/", d->port);
        t->check_type = CHECK_HTTP; snprintf(t->check_path, sizeof t->check_path, "/api/v1/info");
        snprintf(t->icon, sizeof t->icon, "glyph:grid");
    } else if (s && !jp_bool(s, "system", 0)) {
        int idx0 = sig_index(s, d->port);
        /* one tile per port (owner decision recog5): the signature's first port is "sig:<id>", every other port
           "sig:<id>:<port>" with its own name, health check, process and pm_id (registry_resolve). A port the signature
           does not list (found by its title in a full scan) is the service itself: "sig:<id>" */
        if (idx0 == 0 || idx0 == 99) snprintf(t->id, sizeof t->id, "sig:%.35s", d->sig);
        else snprintf(t->id, sizeof t->id, "sig:%.29s:%d", d->sig, d->port);
        snprintf(t->sig, sizeof t->sig, "%s", d->sig);
        const jnode_t *http = jp_get(jp_get(s, "match"), "http");
        int is_http = d->kind == PR_HTTP;
        t->check_type = CHECK_HTTP;
        snprintf(t->check_path, sizeof t->check_path, "%s", is_http ? jp_str(http, "path", "/") : "/");
        int idx = sig_index(s, d->port);
        if (idx == 99 || idx > 0) {   /* another port than the signature's (full scan), or only a child port is open */
            const jnode_t *pe = probe_sig_port(s, d->port, NULL);
            if (idx == 99 && scheme_of(d)) snprintf(t->url, sizeof t->url, "%s://{host}:%d/", scheme_of(d), d->port);
            else child_url(pe, d, t->url, sizeof t->url);
            if (idx != 99) snprintf(t->check_path, sizeof t->check_path, "%s", jp_str(pe, "path", "/"));
        }
        /* name/url/icon/pm_id come from the signature through registry_resolve */
    } else {
        m->unknown = 1;
        snprintf(t->id, sizeof t->id, "unk:%d", d->port);
        t->check_type = CHECK_HTTP;
        snprintf(t->check_path, sizeof t->check_path, "/");
        if (scheme_of(d)) snprintf(t->url, sizeof t->url, "%s://{host}:%d/", scheme_of(d), d->port);
        jbuf_t j; jb_init(&j);
        const jnode_t *g = d->guess[0] ? sig_by_id(d->guess) : NULL;
        char gn[64] = "";
        if (g) snprintf(gn, sizeof gn, "%s", jp_str(jp_get(g, "name"), "en", d->guess));
        if (s) { m->system = 1; jp_write(&j, jp_get(s, "name")); }
        else if (d->title[0]) { jb_obj_begin(&j); jb_kv_str(&j, "en", d->title); jb_obj_end(&j); }
        else if (gn[0]) {
            char en[96], ru[128];
            snprintf(en, sizeof en, "Maybe %s (:%d)", gn, d->port); snprintf(ru, sizeof ru, "Возможно, %s (:%d)", gn, d->port);
            jb_obj_begin(&j); jb_kv_str(&j, "en", en); jb_kv_str(&j, "ru", ru); jb_obj_end(&j);
        }
        if (!j.oom && j.len && j.len < sizeof t->name) memcpy(t->name, j.buf, j.len + 1);
        jb_free(&j);
    }
}

/* port of an "unk:<port>" / "self:<port>" id, 0 for other ids */
static int id_port(const char *id) {
    return !strncmp(id, "unk:", 4) ? atoi(id + 4) : !strncmp(id, "self:", 5) ? atoi(id + 5) : 0;
}

/* lock held: a "sig:" config tile is about one port: "sig:<id>:<port>" that port, "sig:<id>" the signature's first (or an unlisted one) */
static int same_port(const cfg_tile_t *raw, const dentry_t *d) {
    int want = registry_id_port(raw->id);
    if (want) return d->port == want;
    const jnode_t *s = sig_by_id(d->sig);
    int i = s ? sig_index(s, d->port) : 0;
    return i == 0 || i == 99;
}

/* lock held: the found service a config tile is about, or NULL. A tile added by hand is matched by its port (only for
   links to this console), so it gets the payload's icon and launch/stop as well. */
static const dentry_t *live_of(const cfg_tile_t *raw) {
    const dentry_t *best = NULL;
    int p = id_port(raw->id), manual = !raw->sig[0] && cfg_tile_manual(raw);
    if (manual && (strncmp(raw->url, "http://{host}", 13) || raw->check_port <= 0)) return NULL;
    for (int i = 0; i < g_nd; i++) {
        const dentry_t *d = &g_d[i];
        int hit = p ? d->port == p : manual ? d->port == raw->check_port && d->sig[0] && strcmp(d->sig, DISC_SELF_SIG)
                : !strcmp(d->sig, raw->sig) && same_port(raw, d);
        if (hit && (!best || (d->present && !best->present))) best = d;
    }
    return best;
}

/* 1 = a name the user never chose: "Service :<port>" / its ru variant, "Maybe X (:<port>)" / its ru variant,
   the page title an unknown service was shown with, or no name. Such a hand-made tile takes the signature's name. */
int disc_placeholder_name(const char *name, int port, const char *title) {
    if (!name || !name[0]) return 1;
    jnode_t *n = jp_parse(name, strlen(name), NULL, 0);
    if (!n) return 0;
    int all = n->t == JN_OBJ && n->count > 0;
    char a[32], b[32], c[24];
    snprintf(a, sizeof a, "Service :%d", port); snprintf(b, sizeof b, "\xd0\xa1\xd0\xb5\xd1\x80\xd0\xb2\xd0\xb8\xd1\x81 :%d", port);
    snprintf(c, sizeof c, "(:%d)", port);
    for (const jnode_t *e = n->t == JN_OBJ ? n->child : NULL; e && all; e = e->next) {
        if (e->t != JN_STR) { all = 0; break; }
        size_t l = strlen(e->s), cl = strlen(c);
        int maybe = l > cl && !strcmp(e->s + l - cl, c) && (!strncmp(e->s, "Maybe ", 6) || !strncmp(e->s, "\xd0\x92\xd0\xbe\xd0\xb7\xd0\xbc\xd0\xbe\xd0\xb6\xd0\xbd\xd0\xbe, ", 18));
        all = !strcmp(e->s, a) || !strcmp(e->s, b) || maybe || (title && title[0] && !strcmp(e->s, title));
    }
    jp_free(n);
    return all;
}

/* lock held; see disc_overlay */
static int overlay(const cfg_tile_t *raw, cfg_tile_t *out, disc_meta_t *meta, long long now) {
    const dentry_t *d = live_of(raw);
    int p = id_port(raw->id), manual = cfg_tile_manual(raw), edited = cfg_tile_edited(raw);
    *out = *raw;
    memset(meta, 0, sizeof *meta);
    int known = d && d->sig[0] && strcmp(d->sig, DISC_SELF_SIG);
    if (!manual && !edited && !raw->hidden && (!d || (p && known))) return -1;
    if (p) {
        meta->port = p; meta->unknown = 1;
        if (!out->check_port) { out->check_port = p; out->check_type = CHECK_HTTP; strcpy(out->check_path, "/"); }
    }
    if (!d) return 0;
    if (manual && !raw->sig[0]) {
        snprintf(out->sig, sizeof out->sig, "%s", d->sig);
        if (disc_placeholder_name(out->name, d->port, d->title)) out->name[0] = 0;   /* the signature names it */
        return 0;
    }
    cfg_tile_t b;
    build(d, &b, meta, now);
    if (edited) meta->inactive = 0;
    if (!out->sig[0]) snprintf(out->sig, sizeof out->sig, "%s", b.sig);
    if (!out->name[0]) snprintf(out->name, sizeof out->name, "%s", b.name);
    if (!out->url[0]) snprintf(out->url, sizeof out->url, "%s", b.url);
    if (!out->icon[0]) snprintf(out->icon, sizeof out->icon, "%s", b.icon);
    if (!raw->check_port) { out->check_type = b.check_type; out->check_port = b.check_port; snprintf(out->check_path, sizeof out->check_path, "%s", b.check_path); }
    return 1;
}

int disc_overlay(const cfg_tile_t *raw, cfg_tile_t *out, disc_meta_t *meta) {
    pthread_mutex_lock(&mu);
    int rc = overlay(raw, out, meta, time(NULL));
    pthread_mutex_unlock(&mu);
    return rc;
}

/* lock held: the config already has a tile for this service */
static int covered(const cfg_t *c, const dentry_t *d) {
    for (int i = 0; i < c->ntiles; i++) {
        cfg_tile_t eff, t; disc_meta_t m;
        if (overlay(&c->tiles[i], &eff, &m, 0) < 0) continue;
        if (d->sig[0] && !strcmp(c->tiles[i].sig, d->sig) && !id_port(c->tiles[i].id) && same_port(&c->tiles[i], d)) return 1;
        registry_resolve(&eff, &t);
        if (t.check_port == d->port) return 1;
    }
    return 0;
}

int disc_tiles(const cfg_t *c, cfg_tile_t *out, disc_meta_t *meta, int max) {
    int n = 0;
    long long now = time(NULL);
    pthread_mutex_lock(&mu);
    for (int i = 0; i < g_nd && n < max; i++) {
        if (covered(c, &g_d[i])) continue;
        /* one tile per port: a service of several ports (Transmission 9091 UI / 9092 manager) shows each as its own tile */
        build(&g_d[i], &out[n], &meta[n], now);
        n++;
    }
    pthread_mutex_unlock(&mu);
    /* by port, not in the order the scanner found them (the state list, /api/v1/discovery and SSE patches) */
    for (int a = 1; a < n; a++)
        for (int b = a; b > 0 && meta[b - 1].port > meta[b].port; b--) {
            cfg_tile_t tt = out[b]; out[b] = out[b - 1]; out[b - 1] = tt;
            disc_meta_t tm = meta[b]; meta[b] = meta[b - 1]; meta[b - 1] = tm;
        }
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
