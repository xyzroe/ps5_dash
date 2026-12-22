/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "api.h"
#include "config.h"
#include "discovery.h"
#include "netif.h"
#include "instance.h"
#include "shortcut.h"
#include "svcprobe.h"
#include "health.h"
#include "pldmgr.h"
#include "media.h"
#include "fspick.h"
#include "pstop.h"
#include "platform.h"
#include "json.h"
#include "jsonp.h"
#include "log.h"
#include "registry.h"
#include "sse.h"
#include "static.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PS5DASH_REPO_URL
#define PS5DASH_REPO_URL ""          /* set by the Makefile (REPO_URL) */
#endif

#define MAX_NOTICES 8
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;   /* config + notices */
static cfg_t *g_cfg;
static int g_readonly;           /* config.json is from a newer version: never overwrite */
static api_ctx_t g_ctx;
static char g_dir[192];
static struct { char code[32]; char detail[200]; } g_notice[MAX_NOTICES];
static int g_nnotice;

void api_notice(const char *code, const char *detail) {
    pthread_mutex_lock(&g_mu);
    int i;
    for (i = 0; i < g_nnotice && strcmp(g_notice[i].code, code); i++) {}
    if (i == g_nnotice && g_nnotice < MAX_NOTICES) g_nnotice++;
    if (i < MAX_NOTICES) {
        snprintf(g_notice[i].code, sizeof g_notice[i].code, "%s", code);
        snprintf(g_notice[i].detail, sizeof g_notice[i].detail, "%s", detail ? detail : "");
    }
    pthread_mutex_unlock(&g_mu);
    lg("notice %s: %s", code, detail ? detail : "");
    registry_bump();
}

static void api_notice_clear(const char *code) {
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < g_nnotice; i++)
        if (!strcmp(g_notice[i].code, code)) { memmove(&g_notice[i], &g_notice[i + 1], sizeof *g_notice * (size_t)(g_nnotice - i - 1)); g_nnotice--; break; }
    pthread_mutex_unlock(&g_mu);
    registry_bump();
}

/* ---- runtime tile (cfg lock held) ----
   One model for every tile: `t` is the effective tile (stored edits over the found service over the signature),
   `raw` the config entry or NULL for a found service without edits. */
typedef struct { cfg_tile_t t; const cfg_tile_t *raw; disc_meta_t meta; int live; } rtile_t;

/* config entry -> effective tile; 0 = nothing to show (only a place is stored, the service is not there) */
static int rtile_cfg(const cfg_tile_t *raw, rtile_t *o) {
    cfg_tile_t eff;
    o->raw = raw;
    o->live = disc_overlay(raw, &eff, &o->meta);
    registry_resolve(&eff, &o->t);
    return o->live >= 0;
}
/* any tile by id, found or stored; 0 = no such tile */
static int rtile_get(const char *id, rtile_t *o) {
    int i = cfg_tile_find(g_cfg, id);
    if (i >= 0 && rtile_cfg(&g_cfg->tiles[i], o)) return 1;
    cfg_tile_t d;
    if (!disc_get(g_cfg, id, &d, &o->meta)) return 0;
    o->raw = NULL; o->live = 1;
    registry_resolve(&d, &o->t);
    return 1;
}

static void disc_meta_json(jbuf_t *j, const disc_meta_t *m);
static void tile_runtime_json(jbuf_t *j, const rtile_t *rt) {
    const cfg_tile_t t = rt->t, *raw = rt->raw;
    int manual = cfg_tile_manual(&t);
    /* a found service without a signature stays "unknown" until the user names it or puts it into a group */
    int unknown = !manual && strncmp(t.id, "sig:", 4) && !(t.sig[0] && strcmp(t.sig, DISC_SELF_SIG)) && !(raw && (raw->name[0] || raw->group[0]));
    health_t h; memset(&h, 0, sizeof h); h.rtt_ms = -1;
    int has = registry_health(t.id, &h);
    jb_obj_begin(j);
    jb_kv_str(j, "id", t.id);
    jb_kv_raw(j, "name", t.name[0] ? t.name : NULL);
    jb_kv_str(j, "icon", t.icon[0] ? t.icon : NULL);
    jb_kv_str(j, "url", t.url);
    jb_kv_str(j, "state", has ? health_state_name(h.state) : "unknown");
    if (has && h.state == HS_OFFLINE) jb_kv_int(j, "lastStatus", h.status); else jb_kv_raw(j, "lastStatus", NULL);
    int pm_launch = 0;
    jbuf_t pm; jb_init(&pm);
    pldmgr_tile_json(&pm, t.pm_id, has && (h.state == HS_ONLINE || h.state == HS_CHECKING), &pm_launch);
    jb_kv_str(j, "pm_id", t.pm_id[0] ? t.pm_id : NULL);
    char icf[80], icu[96];
    if (pldmgr_icon_file(t.pm_id, icf, sizeof icf)) { snprintf(icu, sizeof icu, "/icon/pm/%s", icf); jb_kv_str(j, "pm_icon", icu); }
    else jb_kv_raw(j, "pm_icon", NULL);
    jb_kv_raw(j, "pm", pm.oom ? NULL : pm.buf);
    jb_free(&pm);
    jb_kv_str(j, "kind", manual ? "manual" : unknown ? "unknown" : "service");
    jb_kv_str(j, "signatureId", t.sig[0] ? t.sig : NULL);
    jb_key(j, "check"); jb_obj_begin(j);
    jb_kv_str(j, "type", t.check_type == CHECK_HTTP ? "http" : "none"); jb_kv_int(j, "port", t.check_port); jb_kv_str(j, "path", t.check_path);
    jb_key(j, "expect"); jb_arr_begin(j);
    for (int i = 0; i < t.nexpect; i++) { jb_val_comma(j); jb_printf(j, "%d", t.expect[i]); }
    jb_arr_end(j); jb_obj_end(j);
    jb_kv_bool(j, "edited", !manual && raw && cfg_tile_edited(raw)); jb_kv_bool(j, "hidden", t.hidden); jb_kv_int(j, "order", t.order);
    jb_kv_str(j, "groupId", t.group[0] ? t.group : NULL);
    if (rt->live > 0) disc_meta_json(j, &rt->meta);
    jb_key(j, "actions"); jb_obj_begin(j);
    jb_kv_bool(j, "open", t.url[0] != 0); jb_kv_bool(j, "launch", pm_launch);
    char proc[96];
    jb_kv_bool(j, "stop", has && h.state == HS_ONLINE && registry_sig_process(t.sig, proc, sizeof proc) && pldmgr_installed(t.pm_id));
    jb_kv_bool(j, "hide", !manual); jb_kv_bool(j, "delete", manual);
    jb_obj_end(j);
    jb_obj_end(j);
}

static void notices_json(jbuf_t *j) {
    jb_arr_begin(j);
    for (int i = 0; i < g_nnotice; i++) {
        jb_val_comma(j); jb_obj_begin(j);
        jb_kv_str(j, "code", g_notice[i].code); jb_kv_str(j, "detail", g_notice[i].detail);
        jb_obj_end(j);
    }
    jb_arr_end(j);
}

static void server_json(jbuf_t *j) {
    jb_obj_begin(j);
    jb_kv_str(j, "app", g_ctx.app); jb_kv_str(j, "version", g_ctx.version); jb_kv_str(j, "platform", g_ctx.platform);
    jb_kv_int(j, "port", g_ctx.port); jb_kv_int(j, "base_port", g_ctx.base_port);
    jb_kv_bool(j, "fallback_port", g_ctx.port != g_ctx.base_port); jb_kv_bool(j, "took_over", g_ctx.took_over);
    jb_kv_int(j, "uptime", (long long)(time(NULL) - g_ctx.start));
    jb_kv_bool(j, "dev_mode", static_dev_active()); jb_kv_bool(j, "config_readonly", g_readonly);
    jb_kv_int(j, "signatures", registry_sig_count());
    char ip[48]; int net = netif_ip(ip, sizeof ip);
    jb_kv_str(j, "host_ip", ip); jb_kv_bool(j, "network", net);
    jb_kv_str(j, "repo", PS5DASH_REPO_URL);
    jb_obj_end(j);
}

static void state_etag(char *out, size_t cap) { snprintf(out, cap, "W/\"s%ld-c%ld\"", registry_rev(), g_cfg->rev); }

static void disc_tiles_json(jbuf_t *j);
static int extra_tiles(const cfg_t *c, cfg_tile_t *out, int max);
static int overlay_tile(const cfg_tile_t *raw, cfg_tile_t *out);
static void state_json(jbuf_t *j) {
    char etag[64]; state_etag(etag, sizeof etag);
    jb_obj_begin(j);
    jb_kv_str(j, "etag", etag);
    jb_kv_int(j, "config_rev", g_cfg->rev);
    jb_key(j, "server"); server_json(j);
    jb_key(j, "settings"); cfg_settings_json(j, &g_cfg->s);
    jb_key(j, "groups"); jb_arr_begin(j);
    for (int i = 0; i < g_cfg->ngroups; i++) {
        const cfg_group_t *g = &g_cfg->groups[i];
        jb_val_comma(j); jb_obj_begin(j);
        jb_kv_str(j, "id", g->id); jb_kv_raw(j, "name", g->name); jb_kv_int(j, "order", g->order); jb_kv_bool(j, "collapsed", g->collapsed);
        jb_obj_end(j);
    }
    jb_arr_end(j);
    jb_key(j, "tiles"); jb_arr_begin(j);
    for (int i = 0; i < g_cfg->ntiles; i++) {
        rtile_t rt;
        if (rtile_cfg(&g_cfg->tiles[i], &rt)) { jb_val_comma(j); tile_runtime_json(j, &rt); }
    }
    disc_tiles_json(j);
    jb_arr_end(j);
    jb_key(j, "scan"); disc_scan_json(j);
    jb_key(j, "shortcut"); shortcut_status_json(j);
    jb_key(j, "pldmgr"); pldmgr_state_json(j);
    jb_key(j, "media"); media_state_json(j);
    jb_key(j, "notices"); notices_json(j);
    jb_obj_end(j);
}

/* health change -> SSE "state" patch with the one tile */
static void on_tile_change(const char *id) {
    jbuf_t j; jb_init(&j);
    pthread_mutex_lock(&g_mu);
    rtile_t rt;
    int found = rtile_get(id, &rt);
    if (found) {
        char etag[64]; state_etag(etag, sizeof etag);
        jb_obj_begin(&j); jb_kv_str(&j, "etag", etag);
        jb_key(&j, "tiles"); jb_arr_begin(&j); jb_val_comma(&j);
        tile_runtime_json(&j, &rt);
        jb_arr_end(&j);
        jb_obj_end(&j);
    }
    pthread_mutex_unlock(&g_mu);
    if (found && !j.oom) sse_publish("state", j.buf);
    jb_free(&j);
}

static void send_jbuf(int fd, int code, jbuf_t *j, const char *extra) {
    if (j->oom) http_send_error(fd, 500, "oom");
    else http_send(fd, code, "application/json; charset=utf-8", extra, j->buf, j->len);
    jb_free(j);
}

/* parsed JSON body or NULL (400 already sent) */
static jnode_t *body_json(http_conn_t *c, const http_req_t *r) {
    char err[96];
    if (!r->body_len) { http_send_error_detail(c->fd, 400, "invalid_json", "empty body"); return NULL; }
    jnode_t *n = jp_parse(r->body, r->body_len, err, sizeof err);
    if (!n) http_send_error_detail(c->fd, 400, "invalid_json", err);
    else if (n->t != JN_OBJ) { jp_free(n); n = NULL; http_send_error_detail(c->fd, 400, "invalid_json", "expected an object"); }
    return n;
}

/* optional "rev" in the body must equal the current config rev (lock held) */
static int rev_ok(http_conn_t *c, const jnode_t *b) {
    const jnode_t *rv = jp_get(b, "rev");
    if (!rv) return 1;
    if (jp_is_int(rv) && (long)rv->n == g_cfg->rev) return 1;
    char d[64]; snprintf(d, sizeof d, "current rev is %ld", g_cfg->rev);
    http_send_error_detail(c->fd, 409, "rev_conflict", d);
    return 0;
}

/* lock held: save nc as the new config (rev+1), swap, resync. 0 ok (nothing sent), -1 error response sent */
static int commit(http_conn_t *c, cfg_t *nc) {
    if (g_readonly) { http_send_error_detail(c->fd, 409, "config_readonly", "config.json is from a newer ps5-dash"); return -1; }
    char err[160];
    nc->rev = g_cfg->rev + 1;
    if (cfg_save(g_dir, nc, err, sizeof err)) {
        lg("config: save failed: %s", err);
        http_send_error_detail(c->fd, 500, "save_failed", err);
        return -1;
    }
    memcpy(g_cfg, nc, sizeof *nc);
    registry_set_interval(g_cfg->s.health_interval_s);
    registry_sync(g_cfg);
    disc_set_user(g_cfg, g_ctx.port);
    pldmgr_kick();
    char d[48]; snprintf(d, sizeof d, "{\"config_rev\":%ld}", g_cfg->rev);
    sse_publish("config", d);
    return 0;
}

static cfg_t *cfg_copy(void) { cfg_t *n = malloc(sizeof *n); if (n) memcpy(n, g_cfg, sizeof *n); return n; }

static void h_state(http_conn_t *c, const http_req_t *r) {
    jbuf_t j; jb_init(&j);
    char etag[64], extra[96];
    pthread_mutex_lock(&g_mu);
    state_etag(etag, sizeof etag);
    int same = r->inm[0] && !strcmp(r->inm, etag);
    if (!same) state_json(&j);
    pthread_mutex_unlock(&g_mu);
    snprintf(extra, sizeof extra, "ETag: %s\r\n", etag);
    if (same) { http_send(c->fd, 304, NULL, extra, NULL, 0); jb_free(&j); return; }
    send_jbuf(c->fd, 200, &j, extra);
}

static void h_events(http_conn_t *c, const http_req_t *r) {
    char hello[96];
    pthread_mutex_lock(&g_mu);
    char etag[64]; state_etag(etag, sizeof etag);
    pthread_mutex_unlock(&g_mu);
    jbuf_t j; jb_init(&j); jb_obj_begin(&j); jb_kv_str(&j, "etag", etag); jb_obj_end(&j);
    snprintf(hello, sizeof hello, "%s", j.oom ? "{}" : j.buf);
    jb_free(&j);
    if (sse_serve(c->fd, g_ctx.quit, "hello", hello) < 0) http_send_error_detail(c->fd, 503, "sse_busy", "too many event streams; use polling");
}

static void h_info(http_conn_t *c, const http_req_t *r) {
    jbuf_t j; jb_init(&j);
    pthread_mutex_lock(&g_mu);
    server_json(&j);
    pthread_mutex_unlock(&g_mu);
    send_jbuf(c->fd, 200, &j, NULL);
}

static void h_settings_get(http_conn_t *c, const http_req_t *r) {
    jbuf_t j; jb_init(&j);
    pthread_mutex_lock(&g_mu);
    jb_obj_begin(&j); jb_kv_int(&j, "rev", g_cfg->rev); jb_key(&j, "settings"); cfg_settings_json(&j, &g_cfg->s); jb_obj_end(&j);
    pthread_mutex_unlock(&g_mu);
    send_jbuf(c->fd, 200, &j, NULL);
}

static void h_settings_put(http_conn_t *c, const http_req_t *r) {
    jnode_t *b = body_json(c, r);
    if (!b) return;
    const jnode_t *s = jp_get(b, "settings");
    if (!s) s = b;                                  /* {"settings":{..},"rev":N} or the bare settings object */
    char err[160];
    pthread_mutex_lock(&g_mu);
    cfg_t *nc = rev_ok(c, b) ? cfg_copy() : NULL;
    if (nc && cfg_settings_from_json(&nc->s, s, 1, err, sizeof err)) { http_send_error_detail(c->fd, 422, "invalid", err); free(nc); nc = NULL; }
    if (nc && !commit(c, nc)) {
        jbuf_t j; jb_init(&j);
        jb_obj_begin(&j); jb_kv_int(&j, "rev", g_cfg->rev); jb_key(&j, "settings"); cfg_settings_json(&j, &g_cfg->s); jb_obj_end(&j);
        pthread_mutex_unlock(&g_mu);
        send_jbuf(c->fd, 200, &j, NULL);
    } else pthread_mutex_unlock(&g_mu);
    free(nc);
    jp_free(b);
}

/* POST settings/reset: every setting back to its default except the port (tiles, groups and uploads stay) */
static void h_settings_reset(http_conn_t *c, const http_req_t *r) {
    pthread_mutex_lock(&g_mu);
    cfg_t *nc = cfg_copy();
    if (nc) {
        cfg_t *d = malloc(sizeof *d);
        if (d) { cfg_defaults(d); d->s.port = nc->s.port; nc->s = d->s; free(d); }
        if (d && !commit(c, nc)) {
            jbuf_t j; jb_init(&j);
            jb_obj_begin(&j); jb_kv_int(&j, "rev", g_cfg->rev); jb_key(&j, "settings"); cfg_settings_json(&j, &g_cfg->s); jb_obj_end(&j);
            pthread_mutex_unlock(&g_mu);
            lg("settings: reset to defaults");
            send_jbuf(c->fd, 200, &j, NULL);
            free(nc);
            return;
        }
        if (!d) http_send_error(c->fd, 500, "oom");
    } else http_send_error(c->fd, 500, "oom");
    pthread_mutex_unlock(&g_mu);
    free(nc);
}

static void h_pm_catalog(http_conn_t *c, const http_req_t *r) {
    jbuf_t j; jb_init(&j);
    pldmgr_catalog_json(&j);
    send_jbuf(c->fd, 200, &j, NULL);
}

/* GET /icon/pm/<file>: Payload Manager icon from the cache (pldmgr.c); other /icon/ paths are uploads (media.c) */
static void h_icon(http_conn_t *c, const http_req_t *r) {
    if (strncmp(r->path, "/icon/pm/", 9)) { media_h_get(c, r); return; }
    media_send_cached(c, r, pldmgr_icon_dir(), r->path + 9);
}

static void h_config_get(http_conn_t *c, const http_req_t *r) {
    jbuf_t j; jb_init(&j);
    pthread_mutex_lock(&g_mu);
    cfg_write_json(&j, g_cfg);
    pthread_mutex_unlock(&g_mu);
    send_jbuf(c->fd, 200, &j, NULL);
}

/* PUT config (rev must match) and POST import (rev ignored) */
static void replace_config(http_conn_t *c, const http_req_t *r, int check_rev) {
    jnode_t *b = body_json(c, r);
    if (!b) return;
    char err[160];
    cfg_t *nc = malloc(sizeof *nc);
    pthread_mutex_lock(&g_mu);
    if (!nc) http_send_error(c->fd, 503, "oom");
    else if (check_rev && !jp_get(b, "rev")) http_send_error_detail(c->fd, 428, "rev_required", "PUT config needs the current rev");
    else if (check_rev && !rev_ok(c, b)) {}
    else if (cfg_from_json(nc, b, err, sizeof err)) http_send_error_detail(c->fd, 422, "invalid", err);
    else if (!commit(c, nc)) {
        char d[64]; snprintf(d, sizeof d, "{\"ok\":true,\"rev\":%ld}", g_cfg->rev);
        http_send_json(c->fd, 200, d);
        lg("config: %s (rev %ld, %d tiles)", check_rev ? "replaced" : "imported", g_cfg->rev, g_cfg->ntiles);
    }
    pthread_mutex_unlock(&g_mu);
    free(nc);
    jp_free(b);
}
static void h_config_put(http_conn_t *c, const http_req_t *r) { replace_config(c, r, 1); }

/* POST import/fs {"path"}: import of a config file from the console's disks (fspick.h rules) */
static void h_import_fs(http_conn_t *c, const http_req_t *r) {
    jnode_t *b = body_json(c, r);
    if (!b) return;
    const char *path = jp_str(b, "path", "");
    char *txt = NULL; size_t n = 0;
    int rc = path[0] ? fspick_read_json(path, 512 * 1024, &txt, &n) : FSP_BADPATH;
    if (rc) { fspick_send_error(c, rc); jp_free(b); return; }
    http_req_t r2 = *r; r2.body = txt; r2.body_len = n;
    lg("config: import from %s", path);
    replace_config(c, &r2, 0);
    free(txt);
    jp_free(b);
}

/* POST export/fs {"dir","name"}: the export file written to the console's disks */
static void h_export_fs(http_conn_t *c, const http_req_t *r) {
    jnode_t *b = body_json(c, r);
    if (!b) return;
    jbuf_t j; jb_init(&j);
    pthread_mutex_lock(&g_mu);
    cfg_write_json(&j, g_cfg);
    pthread_mutex_unlock(&g_mu);
    char out[FSPICK_PATH_MAX + 80];
    int rc = j.oom ? -1 : fspick_write(jp_str(b, "dir", ""), jp_str(b, "name", ""), j.buf, j.len, out, sizeof out);
    jb_free(&j);
    if (rc < 0) http_send_error(c->fd, 500, "oom");
    else if (rc) fspick_send_error(c, rc);
    else {
        jbuf_t o; jb_init(&o);
        jb_obj_begin(&o); jb_kv_bool(&o, "ok", 1); jb_kv_str(&o, "path", out); jb_obj_end(&o);
        lg("config: exported to %s", out);
        send_jbuf(c->fd, 200, &o, NULL);
    }
    jp_free(b);
}
static void h_import(http_conn_t *c, const http_req_t *r) { replace_config(c, r, 0); }

static void h_export(http_conn_t *c, const http_req_t *r) {
    jbuf_t j; jb_init(&j);
    pthread_mutex_lock(&g_mu);
    cfg_write_json(&j, g_cfg);
    pthread_mutex_unlock(&g_mu);
    send_jbuf(c->fd, 200, &j, "Content-Disposition: attachment; filename=\"ps5-dash-config.json\"\r\n");
}

static void send_tile(http_conn_t *c, int code, int idx) {   /* lock held */
    jbuf_t j; jb_init(&j);
    rtile_t rt; rtile_cfg(&g_cfg->tiles[idx], &rt);
    jb_obj_begin(&j); jb_kv_int(&j, "rev", g_cfg->rev); jb_key(&j, "tile"); tile_runtime_json(&j, &rt); jb_obj_end(&j);
    send_jbuf(c->fd, code, &j, NULL);
}

static void h_tiles_post(http_conn_t *c, const http_req_t *r) {
    jnode_t *b = body_json(c, r);
    if (!b) return;
    const jnode_t *t = jp_get(b, "tile");
    if (!t) t = b;
    char err[160];
    pthread_mutex_lock(&g_mu);
    cfg_t *nc = rev_ok(c, b) ? cfg_copy() : NULL;
    if (nc && nc->ntiles >= CFG_MAX_TILES) { http_send_error_detail(c->fd, 409, "too_many_tiles", "64 tiles max"); free(nc); nc = NULL; }
    if (nc) {
        cfg_tile_t *nt = &nc->tiles[nc->ntiles];
        memset(nt, 0, sizeof *nt);
        int maxo = -1;
        for (int i = 0; i < nc->ntiles; i++) if (nc->tiles[i].order > maxo) maxo = nc->tiles[i].order;
        if (cfg_tile_from_json(nt, t, 0, err, sizeof err)) { http_send_error_detail(c->fd, 422, "invalid", err); free(nc); nc = NULL; }
        else {
            if (!jp_get(t, "order")) nt->order = maxo + 1;
            if (nt->sig[0]) snprintf(nt->id, sizeof nt->id, "sig:%.35s", nt->sig);
            else snprintf(nt->id, sizeof nt->id, "man:u%d", nc->next_id++);
            if (cfg_tile_find(nc, nt->id) >= 0) { http_send_error_detail(c->fd, 409, "duplicate", nt->id); free(nc); nc = NULL; }
            else nc->ntiles++;
        }
    }
    if (nc && !commit(c, nc)) { lg("tiles: added %s", g_cfg->tiles[g_cfg->ntiles - 1].id); send_tile(c, 201, g_cfg->ntiles - 1); }
    pthread_mutex_unlock(&g_mu);
    free(nc);
    jp_free(b);
}

/* index of the config entry for a tile that can be changed: the existing one, or a new empty one in nc for a found
   service (only its place is taken over; the change itself is applied by the caller). -1 no such tile, -2 full */
static int tile_entry(cfg_t *nc, const char *id) {
    int idx = cfg_tile_find(nc, id);
    if (idx >= 0) return idx;
    cfg_tile_t d; disc_meta_t m;
    if (!disc_get(g_cfg, id, &d, &m)) return -1;
    if (nc->ntiles >= CFG_MAX_TILES) return -2;
    cfg_tile_t *t = &nc->tiles[nc->ntiles];
    memset(t, 0, sizeof *t);
    snprintf(t->id, sizeof t->id, "%s", d.id);
    snprintf(t->sig, sizeof t->sig, "%s", d.sig);
    t->order = d.order;
    return nc->ntiles++;
}

static void tile_entry_error(http_conn_t *c, int idx, const char *id) {
    if (idx == -1) http_send_error_detail(c->fd, 404, "no_such_tile", id);
    else http_send_error_detail(c->fd, 409, "too_many_tiles", "64 tiles max");
}

/* PUT layout {"tiles": [{id, order, groupId}], "groups"?: [...], "rev"?}: places of any tiles and the group list in
   one save */
static void h_layout(http_conn_t *c, const http_req_t *r) {
    jnode_t *b = body_json(c, r);
    if (!b) return;
    char err[160] = "";
    const jnode_t *ts = jp_get(b, "tiles"), *gs = jp_get(b, "groups");
    pthread_mutex_lock(&g_mu);
    cfg_t *nc = rev_ok(c, b) ? cfg_copy() : NULL;
    int bad = 0;
    if (nc && ts && ts->t != JN_ARR) { snprintf(err, sizeof err, "tiles: expected array"); bad = 1; }
    if (nc && !bad && gs) bad = cfg_groups_from_json(nc, gs, err, sizeof err) != 0;
    for (const jnode_t *e = nc && !bad && ts ? ts->child : NULL; e && !bad; e = e->next) {
        const char *id = jp_str(e, "id", ""), *gid = jp_str(e, "groupId", "");
        const jnode_t *o = jp_get(e, "order");
        if (!jp_is_int(o) || o->n < 0 || o->n > 100000) { snprintf(err, sizeof err, "order: expected integer 0..100000"); bad = 1; break; }
        int idx = tile_entry(nc, id), k = 0;
        if (idx == -1) continue;                     /* gone meanwhile: the rest is still saved */
        if (idx < 0) { tile_entry_error(c, idx, id); free(nc); nc = NULL; break; }
        while (k < nc->ngroups && strcmp(nc->groups[k].id, gid)) k++;
        nc->tiles[idx].order = (int)o->n;
        snprintf(nc->tiles[idx].group, sizeof nc->tiles[idx].group, "%s", k < nc->ngroups ? gid : "");
    }
    if (nc && bad) http_send_error_detail(c->fd, 422, "invalid", err);
    else if (nc && !commit(c, nc)) {
        char d[64]; snprintf(d, sizeof d, "{\"ok\":true,\"rev\":%ld}", g_cfg->rev);
        http_send_json(c->fd, 200, d);
    }
    pthread_mutex_unlock(&g_mu);
    free(nc);
    jp_free(b);
}

static void tile_pm_launch(http_conn_t *c, const http_req_t *r, const char *id);
static void tile_stop(http_conn_t *c, const char *id);

/* /api/v1/tiles/<id>[/<action>] : PATCH, DELETE, POST launch (M4) | stop (ux3) */
static void h_tile_item(http_conn_t *c, const http_req_t *r) {
    char raw[200], id[64], action[24] = "";
    snprintf(raw, sizeof raw, "%s", r->path + strlen("/api/v1/tiles/"));
    char *slash = strchr(raw, '/');
    if (slash) { *slash = 0; snprintf(action, sizeof action, "%s", slash + 1); }
    if (http_url_decode(raw, strlen(raw), id, sizeof id) <= 0) { http_send_error(c->fd, 404, "not_found"); return; }
    int is_post = !strcmp(r->method, "POST");
    if (is_post != (action[0] != 0)) { http_send_error(c->fd, action[0] ? 405 : 404, action[0] ? "method_not_allowed" : "not_found"); return; }
    if (is_post) {
        if (!strcmp(action, "launch")) tile_pm_launch(c, r, id);
        else if (!strcmp(action, "stop")) tile_stop(c, id);
        else http_send_error(c->fd, 404, "not_found");
        return;
    }
    jnode_t *b = NULL;
    if (!strcmp(r->method, "PATCH") && !(b = body_json(c, r))) return;
    char err[160];
    pthread_mutex_lock(&g_mu);
    cfg_t *nc = !b || rev_ok(c, b) ? cfg_copy() : NULL;
    int idx = !nc ? 0 : b ? tile_entry(nc, id) : cfg_tile_find(nc, id);
    if (idx < 0) tile_entry_error(c, idx, id);
    else if (nc) {
        char keep[sizeof nc->tiles[0].id]; snprintf(keep, sizeof keep, "%s", nc->tiles[idx].id);
        if (b) {
            const jnode_t *t = jp_get(b, "tile");
            if (cfg_tile_from_json(&nc->tiles[idx], t ? t : b, 1, err, sizeof err)) {
                http_send_error_detail(c->fd, 422, "invalid", err); free(nc); nc = NULL;
            } else snprintf(nc->tiles[idx].id, sizeof nc->tiles[idx].id, "%s", keep);  /* id is immutable */
            if (nc && !commit(c, nc)) send_tile(c, 200, idx);
        } else {
            memmove(&nc->tiles[idx], &nc->tiles[idx + 1], sizeof(cfg_tile_t) * (size_t)(nc->ntiles - idx - 1));
            nc->ntiles--;
            if (!commit(c, nc)) {
                char d[64]; snprintf(d, sizeof d, "{\"ok\":true,\"rev\":%ld}", g_cfg->rev);
                http_send_json(c->fd, 200, d);
                lg("tiles: deleted %s", id);
            }
        }
    }
    pthread_mutex_unlock(&g_mu);
    free(nc);
    jp_free(b);
}

/* POST tiles/{id}/launch [?slot=<slot key>] -> Payload Manager task (pldmgr.c) */
static void tile_pm_launch(http_conn_t *c, const http_req_t *r, const char *id) {
    char slot[128] = "", pm_id[PM_ID_MAX] = "", task[16] = "";
    http_query_get(r->query, "slot", slot, sizeof slot);
    pthread_mutex_lock(&g_mu);
    rtile_t rt;
    int found = rtile_get(id, &rt), online = 0;
    if (found) {
        snprintf(pm_id, sizeof pm_id, "%s", rt.t.pm_id);
        health_t h; online = registry_health(id, &h) && h.state == HS_ONLINE;
    }
    pthread_mutex_unlock(&g_mu);
    if (!found) { http_send_error_detail(c->fd, 404, "no_such_tile", id); return; }
    const char *err = NULL;
    int code = pldmgr_launch(id, pm_id, online, slot, task, sizeof task, &err);
    if (code == 202) {
        char d[96]; snprintf(d, sizeof d, "{\"ok\":true,\"task\":\"%s\"}", task);
        http_send_json(c->fd, 202, d);
    } else http_send_error(c->fd, code, err ? err : "internal_error");
}


/* POST tiles/{id}/stop: end the payload's process (pstop.h). Only tiles with a signature that has match.process,
   bound to an installed Payload Manager payload and online. 200 {"ok":true,"stopped":N}; 409 not_stoppable |
   not_running | stop_unavailable (no process list) | stop_refused (guards); 500 stop_failed */
static void tile_stop(http_conn_t *c, const char *id) {
    char pat[96] = "", pm_id[PM_ID_MAX] = "";
    int online = 0;
    rtile_t rt;
    pthread_mutex_lock(&g_mu);
    int found = rtile_get(id, &rt);
    if (found) {
        registry_sig_process(rt.t.sig, pat, sizeof pat);
        snprintf(pm_id, sizeof pm_id, "%s", rt.t.pm_id);
        health_t h; online = registry_health(id, &h) && h.state == HS_ONLINE;
    }
    pthread_mutex_unlock(&g_mu);
    if (!found) { http_send_error_detail(c->fd, 404, "no_such_tile", id); return; }
    if (!pat[0] || !pldmgr_installed(pm_id)) { http_send_error(c->fd, 409, "not_stoppable"); return; }
    if (!online) { http_send_error(c->fd, 409, "not_running"); return; }
    static int pids[256]; static char names[256][PLAT_COMM_MAX];   /* one stop at a time (g_stop_mu) */
    static pthread_mutex_t g_stop_mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&g_stop_mu);
    int n = plat_proc_pids(pids, names, 256), sel[PSTOP_MAX], k = n < 0 ? 0 : pstop_select(pat, pids, names, n, getpid(), sel);
    int done = k > 0 ? pstop_kill(sel, k, 1500) : 0;
    pthread_mutex_unlock(&g_stop_mu);
    lg("tiles: stop %s (%s): %d process(es) matched, %d stopped", id, pat, k, done);
    if (n < 0) http_send_error(c->fd, 409, "stop_unavailable");
    else if (k < 0) http_send_error(c->fd, 409, "stop_refused");
    else if (k == 0) http_send_error(c->fd, 409, "not_running");
    else if (done < k) http_send_error(c->fd, 500, "stop_failed");
    else {
        char d[64]; snprintf(d, sizeof d, "{\"ok\":true,\"stopped\":%d}", done);
        http_send_json(c->fd, 200, d);
        registry_recheck(id);
    }
}

/* pm_ids of all tiles, stored and found (signature pm_id or own binding), deduplicated; called by the pldmgr thread */
static int api_pm_ids(char (*ids)[PM_ID_MAX], int max) {
    static cfg_tile_t dt[DISC_MAX]; static disc_meta_t dm[DISC_MAX];   /* under g_mu */
    int n = 0;
    pthread_mutex_lock(&g_mu);
    int nd = g_cfg ? disc_tiles(g_cfg, dt, dm, DISC_MAX) : 0;
    for (int i = 0; g_cfg && i < g_cfg->ntiles + nd && n < max; i++) {
        cfg_tile_t t;
        if (i >= g_cfg->ntiles) registry_resolve(&dt[i - g_cfg->ntiles], &t);
        else { rtile_t rt; if (!rtile_cfg(&g_cfg->tiles[i], &rt)) continue; t = rt.t; }
        if (!t.pm_id[0]) continue;
        int dup = 0;
        for (int k = 0; k < n && !dup; k++) dup = !strcmp(ids[k], t.pm_id);
        if (!dup) snprintf(ids[n++], PM_ID_MAX, "%s", t.pm_id);
    }
    pthread_mutex_unlock(&g_mu);
    return n;
}

static void on_pm_change(void) {
    registry_bump();
    sse_publish("pldmgr", "{}");
}

/* media.c removed or changed a background that the settings point at: fall back to the default */
void api_background_removed(const char *value) {
    pthread_mutex_lock(&g_mu);
    if (g_cfg && !strcmp(g_cfg->s.bg_value, value) && !g_readonly) {
        cfg_t *nc = cfg_copy();
        if (nc) {
            cfg_t def; cfg_defaults(&def);
            snprintf(nc->s.bg_kind, sizeof nc->s.bg_kind, "%s", def.s.bg_kind);
            snprintf(nc->s.bg_value, sizeof nc->s.bg_value, "%s", def.s.bg_value);
            char err[160]; nc->rev = g_cfg->rev + 1;
            if (!cfg_save(g_dir, nc, err, sizeof err)) {
                memcpy(g_cfg, nc, sizeof *nc);
                char d[48]; snprintf(d, sizeof d, "{\"config_rev\":%ld}", g_cfg->rev);
                sse_publish("config", d);
            }
            free(nc);
        }
    }
    pthread_mutex_unlock(&g_mu);
}

static void h_diag(http_conn_t *c, const http_req_t *r) {
    char *tail = malloc(8192);
    jbuf_t j; jb_init(&j);
    pthread_mutex_lock(&g_mu);
    jb_obj_begin(&j);
    jb_key(&j, "server"); server_json(&j);
    jb_key(&j, "notices"); notices_json(&j);
    jb_kv_int(&j, "tiles", g_cfg->ntiles);
    jb_kv_int(&j, "sse_clients", sse_clients());
    pthread_mutex_unlock(&g_mu);
    if (tail) { log_tail(tail, 8192); jb_kv_str(&j, "log", tail); }
    jb_obj_end(&j);
    free(tail);
    send_jbuf(c->fd, 200, &j, "Content-Disposition: attachment; filename=\"ps5-dash-diag.json\"\r\n");
}

static void (*g_release_port)(void);
void api_set_release_port(void (*fn)(void)) { g_release_port = fn; }

static void h_shutdown(http_conn_t *c, const http_req_t *r) {
    lg("shutdown requested (newer copy takes the port over)");
    http_send_json(c->fd, 202, "{\"ok\":true}");
    if (g_release_port) g_release_port();   /* the newer copy binds right away even if our exit hangs */
    *g_ctx.quit = 1;
    sse_wake_all();
}

static void h_api_404(http_conn_t *c, const http_req_t *r) { http_send_error(c->fd, 404, "not_found"); }

static void h_static(http_conn_t *c, const http_req_t *r) {
    if (static_serve(c->fd, r, r->path) < 0) http_send_error(c->fd, 404, "not_found");
}

#include "api_disc.inc"

const http_route_t api_routes[] = {
    { "GET",    "/api/v1/state",         h_state },
    { "GET",    "/api/v1/events",        h_events },
    { "GET",    "/api/v1/info",          h_info },
    { "GET",    "/api/v1/settings",      h_settings_get },
    { "PUT",    "/api/v1/settings",      h_settings_put },
    { "GET",    "/api/v1/config",        h_config_get },
    { "PUT",    "/api/v1/config",        h_config_put },
    { "GET",    "/api/v1/export",        h_export },
    { "POST",   "/api/v1/import",        h_import },
    { "POST",   "/api/v1/import/fs",     h_import_fs },
    { "POST",   "/api/v1/export/fs",     h_export_fs },
    { "POST",   "/api/v1/tiles",         h_tiles_post },
    { "PATCH",  "/api/v1/tiles/*",       h_tile_item },
    { "DELETE", "/api/v1/tiles/*",       h_tile_item },
    { "POST",   "/api/v1/tiles/*",       h_tile_item },
    { "GET",    "/api/v1/diag",          h_diag },
    { "POST",   "/api/v1/scan",          h_scan },
    { "PUT",    "/api/v1/layout",        h_layout },
    { "POST",   "/api/v1/settings/reset", h_settings_reset },
    { "GET",    "/api/v1/pm/catalog",    h_pm_catalog },
    { "POST",   "/api/v1/icons",         media_h_icon_upload },
    { "POST",   "/api/v1/icons/import",  fspick_h_import_icon },
    { "DELETE", "/api/v1/icons/*",       media_h_icon_delete },
    { "POST",   "/api/v1/background",    media_h_bg_upload },
    { "POST",   "/api/v1/background/import", fspick_h_import },
    { "GET",    "/api/v1/fs",            fspick_h_list },
    { "GET",    "/api/v1/fs/file",       fspick_h_file },
    { "DELETE", "/api/v1/backgrounds/*", media_h_bg_delete },
    { "GET",    "/api/v1/shortcut",      h_shortcut },
    { "POST",   "/api/v1/shortcut",      h_shortcut },
    { "POST",   "/api/v1/shutdown",      h_shutdown },
    { "GET",    "/api/*",                h_api_404 },
    { "POST",   "/api/*",                h_api_404 },
    { "PUT",    "/api/*",                h_api_404 },
    { "PATCH",  "/api/*",                h_api_404 },
    { "DELETE", "/api/*",                h_api_404 },
    { "GET",    "/bg/*",                 media_h_get },
    { "GET",    "/icon/*",               h_icon },
    { "GET",    "/*",                    h_static },
};
const size_t api_nroutes = sizeof api_routes / sizeof *api_routes;

void api_init(const api_ctx_t *ctx, const char *data_dir) {
    g_ctx = *ctx;
    snprintf(g_dir, sizeof g_dir, "%s", data_dir);
    cfg_t *c = malloc(sizeof *c);
    if (!c) { lg("api: out of memory for config"); abort(); }
    char notice[300];
    int rc = cfg_load(data_dir, c, notice, sizeof notice);
    pthread_mutex_lock(&g_mu);
    g_cfg = c;
    g_readonly = rc == CFG_NEWER;
    pthread_mutex_unlock(&g_mu);
    lg("config: %s (rev %ld, %d tiles)", rc == CFG_LOADED ? "loaded" : rc == CFG_DEFAULTS ? "defaults (no config.json yet)" :
       rc == CFG_FROM_BAK ? "restored from .bak" : rc == CFG_REPAIRED ? "loaded, bad tiles dropped" : rc == CFG_NEWER ? "newer schema, read-only" : "broken, defaults", c->rev, c->ntiles);
    if (rc == CFG_FROM_BAK) api_notice("config_from_bak", notice);
    else if (rc == CFG_BROKEN) api_notice("config_broken", notice);
    else if (rc == CFG_REPAIRED) { api_notice("config_repaired", notice); lg("config: %s", notice); }
    else if (rc == CFG_NEWER) api_notice("config_newer", notice);
    registry_on_change(on_tile_change);
    registry_set_extra(extra_tiles);
    registry_set_overlay(overlay_tile);
    media_init(data_dir);
    fspick_init();
    pthread_mutex_lock(&g_mu);
    registry_set_interval(g_cfg->s.health_interval_s);
    disc_init(data_dir, registry_signatures());
    disc_set_user(g_cfg, 0);
    registry_sync(g_cfg);
    pthread_mutex_unlock(&g_mu);
}

int api_config_port(void) { pthread_mutex_lock(&g_mu); int p = g_cfg->s.port; pthread_mutex_unlock(&g_mu); return p; }

void api_set_server(int port, int base_port, int took_over) {
    pthread_mutex_lock(&g_mu);
    g_ctx.port = port; g_ctx.base_port = base_port; g_ctx.took_over = took_over;
    pthread_mutex_unlock(&g_mu);
    pldmgr_on_change(on_pm_change);
    char icd[256]; snprintf(icd, sizeof icd, "%s/cache", g_dir); mkdir(icd, 0755);
    snprintf(icd, sizeof icd, "%s/cache/icons", g_dir); mkdir(icd, 0755);
    if (pldmgr_start(g_ctx.quit, api_pm_ids, 0, icd)) api_notice("pldmgr_failed", "Payload Manager thread could not start");
    if (port != base_port) {
        char d[300]; const char *why = instance_busy_reason();
        snprintf(d, sizeof d, "port %d is busy, using %d%s%s", base_port, port, why[0] ? ": " : "", why);
        api_notice("fallback_port", d);
    }
}
