/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "registry.h"
#include "life.h"
#include "pstop.h"
#include "jsonp.h"
#include "log.h"
#include "svcprobe.h"
#include "json.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REG_MAX (CFG_MAX_TILES + 128)
typedef struct {
    char id[40];
    reg_job_t job;
    health_t h;
    int busy, force;                 /* force: a user refresh is waiting for the next check */
    char proc[96];                   /* match.process of the signature */
} entry_t;

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static entry_t g_e[REG_MAX];
static int g_n;
static unsigned g_gen;
static long g_rev = 1;
static int g_iv = 5;
static jnode_t *g_sigs;          /* signatures array */
static int g_nsigs;
static void (*g_cb)(const char *id);
static int (*g_extra)(const cfg_t *c, cfg_tile_t *out, int max);
static int (*g_overlay)(const cfg_tile_t *raw, cfg_tile_t *out);

const jnode_t *registry_signatures(void) { return jp_get(g_sigs, "signatures"); }
void registry_set_extra(int (*fn)(const cfg_t *c, cfg_tile_t *out, int max)) { g_extra = fn; }
void registry_set_overlay(int (*fn)(const cfg_tile_t *raw, cfg_tile_t *out)) { g_overlay = fn; }

void registry_init(void) { pthread_mutex_lock(&mu); g_n = 0; g_rev++; pthread_mutex_unlock(&mu); }
void registry_on_change(void (*cb)(const char *id)) { g_cb = cb; }
long registry_rev(void) { pthread_mutex_lock(&mu); long r = g_rev; pthread_mutex_unlock(&mu); return r; }
void registry_bump(void) { pthread_mutex_lock(&mu); g_rev++; pthread_mutex_unlock(&mu); }
void registry_set_interval(int s) { pthread_mutex_lock(&mu); g_iv = s < 2 ? 2 : s; pthread_mutex_unlock(&mu); }
int registry_sig_count(void) { return g_nsigs; }
static const jnode_t *sig_find(const char *id);
int registry_id_port(const char *id) {
    if (!id || strncmp(id, "sig:", 4)) return 0;
    const char *c = strrchr(id + 4, ':');
    return c && c[1] ? atoi(c + 1) : 0;
}

/* the process of one port: the port entry's own "process" (a service of several processes, e.g. Transmission's
   daemon on 9091 and manager on 9092), else the signature's match.process */
int registry_sig_process(const char *sig, int port, char *out, size_t cap) {
    int ok = 0;
    out[0] = 0;
    if (!sig || !sig[0]) return 0;
    pthread_mutex_lock(&mu);
    const jnode_t *s = sig_find(sig);
    const jnode_t *pe = s && port > 0 ? probe_sig_port(s, port, NULL) : NULL;
    const char *p = jp_str(pe, "process", "");
    if (!p[0]) p = s ? jp_str(jp_get(s, "match"), "process", "") : "";
    if (p[0]) { snprintf(out, cap, "%s", p); ok = 1; }
    pthread_mutex_unlock(&mu);
    return ok;
}

/* "Service - port name" per language of the port name (signature name: same language, else English) */
static void child_name(const jnode_t *sn, const jnode_t *pn, char *out, size_t cap) {
    jbuf_t j; jb_init(&j); jb_obj_begin(&j);
    for (const jnode_t *e = pn->child; e; e = e->next) {
        if (e->t != JN_STR) continue;
        const char *b = jp_str(sn, e->key, NULL);
        if (!b) b = jp_str(sn, "en", "");
        char v[160];
        if (b[0]) snprintf(v, sizeof v, "%s \xe2\x80\x94 %s", b, e->s); else snprintf(v, sizeof v, "%s", e->s);
        jb_kv_str(&j, e->key, v);
    }
    jb_obj_end(&j);
    if (!j.oom && j.len < cap) memcpy(out, j.buf, j.len + 1);
    jb_free(&j);
}

int registry_load_signatures(const char *json, size_t len) {
    char err[96];
    jnode_t *root = jp_parse(json, len, err, sizeof err);
    if (!root) { lg("registry: signatures.json invalid: %s", err); return -1; }
    const jnode_t *arr = jp_get(root, "signatures");
    if (jp_num(root, "schema_version", 0) != 1 || !arr || arr->t != JN_ARR) {
        lg("registry: signatures.json: unsupported schema"); jp_free(root); return -1;
    }
    pthread_mutex_lock(&mu);
    jp_free(g_sigs);
    g_sigs = root;
    g_nsigs = arr->count;
    pthread_mutex_unlock(&mu);
    return g_nsigs;
}

static const jnode_t *sig_find(const char *id) {
    const jnode_t *arr = jp_get(g_sigs, "signatures");
    for (const jnode_t *s = arr ? arr->child : NULL; s; s = s->next) if (!strcmp(jp_str(s, "id", ""), id)) return s;
    return NULL;
}

void registry_resolve(const cfg_tile_t *t, cfg_tile_t *out) {
    *out = *t;
    if (!t->sig[0]) return;
    pthread_mutex_lock(&mu);
    const jnode_t *s = sig_find(t->sig);
    if (s) {
        /* the tile's port: its check port, the port in its id ("sig:<id>:<port>"), else the signature's first */
        const jnode_t *p0 = jp_at(jp_get(s, "ports"), 0);
        int port = out->check_port > 0 ? out->check_port : registry_id_port(t->id), idx = 0;
        if (port <= 0) port = (int)jp_num(p0, "port", 0);
        const jnode_t *pe = port > 0 ? probe_sig_port(s, port, &idx) : NULL;
        if (!pe || idx == 0) pe = NULL;                 /* only a further port has its own name, url and pm_id */
        if (!out->name[0]) {
            const jnode_t *nm = jp_get(s, "name"), *pn = jp_get(pe, "name");
            if (pn && pn->t == JN_OBJ && pn->count) child_name(nm, pn, out->name, sizeof out->name);
            else {
                jbuf_t j; jb_init(&j); jp_write(&j, nm);
                if (!j.oom && j.len < sizeof out->name) memcpy(out->name, j.buf, j.len + 1);
                jb_free(&j);
            }
        }
        if (!out->url[0]) {
            if (pe) snprintf(out->url, sizeof out->url, "http://{host}:%d%s", port, jp_str(pe, "path", "/"));
            else snprintf(out->url, sizeof out->url, "%s", jp_str(s, "url", ""));
        }
        if (!out->icon[0]) snprintf(out->icon, sizeof out->icon, "%s", jp_str(s, "icon", ""));
        if (!out->pm_id[0]) snprintf(out->pm_id, sizeof out->pm_id, "%s", jp_str(pe, "pm_id", jp_str(s, "pm_id", "")));
        if (out->check_type == CHECK_NONE && out->check_port <= 0 && port > 0) {
            out->check_port = port;
            const jnode_t *http = jp_get(jp_get(s, "match"), "http");
            out->check_type = CHECK_HTTP;
            snprintf(out->check_path, sizeof out->check_path, "%s", pe ? jp_str(pe, "path", "/") : jp_str(http, "path", "/"));
            out->nexpect = 0;
        }
    }
    pthread_mutex_unlock(&mu);
}

static int same_job(const reg_job_t *a, const reg_job_t *b) {
    return a->check_type == b->check_type && a->port == b->port && !strcmp(a->path, b->path) &&
           a->nexpect == b->nexpect && !memcmp(a->expect, b->expect, sizeof(int) * (size_t)a->nexpect);
}

void registry_sync(const cfg_t *c) {
    static entry_t next[REG_MAX];   /* only called under the config lock: one caller at a time */
    static cfg_tile_t extra[REG_MAX - CFG_MAX_TILES];
    int nn = 0, nx = g_extra ? g_extra(c, extra, REG_MAX - CFG_MAX_TILES) : 0;
    for (int i = 0; i < c->ntiles + nx; i++) {
        cfg_tile_t t, eff;
        if (i >= c->ntiles) eff = extra[i - c->ntiles];
        else if (!g_overlay) eff = c->tiles[i];
        else if (g_overlay(&c->tiles[i], &eff) < 0) continue;
        registry_resolve(&eff, &t);
        if (t.check_type == CHECK_NONE || t.check_port <= 0 || probe_port_is_never(t.check_port)) continue;
        entry_t *e = &next[nn++];
        memset(e, 0, sizeof *e);
        snprintf(e->id, sizeof e->id, "%s", t.id);
        snprintf(e->job.id, sizeof e->job.id, "%s", t.id);
        e->job.check_type = t.check_type; e->job.port = t.check_port;
        snprintf(e->job.path, sizeof e->job.path, "%s", t.check_path);
        e->job.nexpect = t.nexpect; memcpy(e->job.expect, t.expect, sizeof e->job.expect);
        e->h.state = HS_CHECKING; e->h.rtt_ms = -1;
        registry_sig_process(t.sig, t.check_port, e->proc, sizeof e->proc);
    }
    pthread_mutex_lock(&mu);
    g_gen++;
    for (int i = 0; i < nn; i++) {
        next[i].job.gen = g_gen;
        for (int k = 0; k < g_n; k++)
            if (!strcmp(g_e[k].id, next[i].id) && same_job(&g_e[k].job, &next[i].job)) { next[i].h = g_e[k].h; next[i].force = g_e[k].force; break; }
    }
    memcpy(g_e, next, sizeof(entry_t) * (size_t)nn);
    g_n = nn;
    g_rev++;
    pthread_mutex_unlock(&mu);
}

/* tiles in a transition first, then the longest waiting */
static long long rank(const entry_t *e) { return e->h.phase == HP_STARTING || e->h.phase == HP_STOPPING ? -1 : e->h.next_ms; }

int registry_next_due(long long now, reg_job_t *job) {
    int found = 0;
    pthread_mutex_lock(&mu);
    int best = -1;
    for (int i = 0; i < g_n; i++)
        if (!g_e[i].busy && g_e[i].h.next_ms <= now && (best < 0 || rank(&g_e[i]) < rank(&g_e[best]))) best = i;
    if (best >= 0) { g_e[best].busy = 1; g_e[best].h.force = g_e[best].force; g_e[best].force = 0; *job = g_e[best].job; found = 1; }
    pthread_mutex_unlock(&mu);
    return found;
}

static void log_transition(const char *id, const health_t *was, const health_t *h, long long now) {
    if (was->phase == HP_STARTING && h->phase == HP_NONE && h->state == HS_ONLINE)
        life_event(id, "online", "online after %lld ms", now - was->phase_ms);
    else if (was->phase == HP_STARTING && h->phase == HP_FAILED)
        life_event(id, "failed", "did not start: %s (%lld ms, last status %d)", h->reason, now - was->phase_ms, h->status);
    else if (was->phase == HP_STARTING && h->phase == HP_NONE)
        life_event(id, "offline", "process appeared but no answer after %lld ms", now - was->phase_ms);
    else if (was->phase == HP_NONE && h->phase == HP_STARTING && h->quiet)
        life_event(id, "starting", "process %d appeared -> starting", h->pid);
    else if (was->phase == HP_STOPPING && h->phase == HP_NONE && h->state == HS_OFFLINE)
        life_event(id, "offline", "offline after %lld ms", now - was->phase_ms);
}

void registry_report(const char *id, unsigned gen, int ok, int rtt, int status, long long now) {
    int changed = 0;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < g_n; i++) {
        if (strcmp(g_e[i].id, id)) continue;
        g_e[i].busy = 0;
        if (g_e[i].job.gen != gen) break;                /* config changed meanwhile */
        health_t was = g_e[i].h;
        changed = health_step(&g_e[i].h, ok, rtt, status, now, g_iv);
        const health_t *h = &g_e[i].h;
        if (g_e[i].force) g_e[i].h.next_ms = 0;          /* asked for while this check was running */
        if (changed) lg_limited(id, 4, 600, "health: %s %s (port %d, status %d)", id, health_view(h), g_e[i].job.port, status);
        log_transition(id, &was, h, now);
        if (changed) g_rev++;                            /* the response time is not shown: no event for it */
        break;
    }
    pthread_mutex_unlock(&mu);
    if (changed && g_cb) g_cb(id);
}

void registry_recheck(const char *id) {
    pthread_mutex_lock(&mu);
    for (int i = 0; i < g_n; i++) if (!strcmp(g_e[i].id, id)) { g_e[i].h.next_ms = 0; g_e[i].force = 1; break; }
    pthread_mutex_unlock(&mu);
}

void registry_recheck_all(void) {
    pthread_mutex_lock(&mu);
    for (int i = 0; i < g_n; i++) { g_e[i].h.next_ms = 0; g_e[i].force = 1; }
    pthread_mutex_unlock(&mu);
}

void registry_port_open(int port) {
    pthread_mutex_lock(&mu);
    for (int i = 0; i < g_n; i++) if (g_e[i].job.port == port && g_e[i].h.state == HS_OFFLINE) g_e[i].h.next_ms = 0;
    pthread_mutex_unlock(&mu);
}

int registry_life(const char *id, void (*fn)(health_t *h, void *arg), void *arg) {
    int found = 0, changed = 0;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < g_n; i++) {
        if (strcmp(g_e[i].id, id)) continue;
        health_t was = g_e[i].h;
        fn(&g_e[i].h, arg);
        log_transition(id, &was, &g_e[i].h, health_now_ms());
        changed = health_view(&was) != health_view(&g_e[i].h);
        if (changed) g_rev++;
        found = 1;
        break;
    }
    pthread_mutex_unlock(&mu);
    if (changed && g_cb) g_cb(id);
    return found;
}

void registry_touch(const char *id) { registry_bump(); if (g_cb) g_cb(id); }

static int in_transition(const health_t *h) { return h->phase == HP_STARTING || h->phase == HP_STOPPING; }
int registry_transitions(void) {
    int k = 0;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < g_n; i++) k += in_transition(&g_e[i].h);
    pthread_mutex_unlock(&mu);
    return k;
}

int registry_procs(const int *pids, char (*names)[PLAT_COMM_MAX], const int *stats, int n, long long now) {
    static char ch[REG_MAX][40];     /* only the life thread */
    int nch = 0, k = 0;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < g_n; i++) {
        if (g_e[i].proc[0]) {
            health_t was = g_e[i].h, *h = &g_e[i].h;
            health_proc(h, pstop_live_pid(g_e[i].proc, pids, names, stats, n), now);
            log_transition(g_e[i].id, &was, h, now);
            if (health_view(&was) != health_view(h) || (was.proc == PROC_ALIVE) != (h->proc == PROC_ALIVE)) {
                snprintf(ch[nch++], sizeof ch[0], "%s", g_e[i].id); g_rev++;
            }
        }
        k += in_transition(&g_e[i].h);
    }
    pthread_mutex_unlock(&mu);
    for (int i = 0; i < nch && g_cb; i++) g_cb(ch[i]);
    return k;
}

int registry_health(const char *id, health_t *out) {
    int found = 0;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < g_n; i++) if (!strcmp(g_e[i].id, id)) { *out = g_e[i].h; found = 1; break; }
    pthread_mutex_unlock(&mu);
    return found;
}
