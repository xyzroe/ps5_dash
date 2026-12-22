/* SPDX-License-Identifier: GPL-3.0-or-later */
/* M2 part of api.c (included there; kept apart so parallel branches touch api.c as little as possible):
   found services in GET state, POST scan, GET/POST shortcut. */

static void disc_meta_json(jbuf_t *j, const disc_meta_t *m) {
    jb_key(j, "discovery"); jb_obj_begin(j);
    jb_kv_int(j, "port", m->port);
    jb_kv_str(j, "kind", m->kind == PR_HTTP ? "http" : m->kind == PR_BANNER ? "banner" : "tcp");
    jb_kv_bool(j, "inactive", m->inactive); jb_kv_bool(j, "present", m->present);
    jb_kv_str(j, "title", m->title[0] ? m->title : NULL);
    jb_kv_str(j, "guess", m->guess[0] ? m->guess : NULL);
    if (m->system) jb_kv_bool(j, "system", 1);
    jb_obj_end(j);
}

static cfg_tile_t g_dt[DISC_MAX];        /* under g_mu */
static disc_meta_t g_dm[DISC_MAX];

static void disc_tiles_json(jbuf_t *j) {   /* g_mu held */
    int n = disc_tiles(g_cfg, g_dt, g_dm, DISC_MAX);
    for (int i = 0; i < n; i++) {
        rtile_t rt;
        rt.raw = NULL; rt.live = 1; rt.meta = g_dm[i];
        registry_resolve(&g_dt[i], &rt.t);
        jb_val_comma(j); tile_runtime_json(j, &rt);
    }
}

static int extra_tiles(const cfg_t *c, cfg_tile_t *out, int max) {   /* from registry_sync, g_mu held */
    static disc_meta_t m[DISC_MAX];
    return disc_tiles(c, out, m, max < DISC_MAX ? max : DISC_MAX);
}

static int overlay_tile(const cfg_tile_t *raw, cfg_tile_t *out) {   /* from registry_sync */
    disc_meta_t m;
    return disc_overlay(raw, out, &m);
}

/* discovery found/lost services: new health entries, Payload Manager status and icons, clients reload the state */
static void on_disc_change(void) {
    pthread_mutex_lock(&g_mu);
    registry_sync(g_cfg);
    pthread_mutex_unlock(&g_mu);
    pldmgr_kick();
    sse_publish("resync", "{\"reason\":\"discovery\"}");
}

static void shortcut_kick(const char *action) {
    char ip[48];
    int net = netif_ip(ip, sizeof ip);
    pthread_mutex_lock(&g_mu); int port = g_ctx.port; pthread_mutex_unlock(&g_mu);
    if (port <= 0) return;
    if (!net && strcmp(action, "remove")) { lg("shortcut: no network yet, the deeplink waits for an interface address"); return; }
    shortcut_request(action, ip, port);
}

static void on_netif_change(void) {
    shortcut_kick("sync");          /* deeplink follows the interface address */
    sse_publish("resync", "{\"reason\":\"netif\"}");
}

void api_port_moved(int port) {
    pthread_mutex_lock(&g_mu);
    g_ctx.port = port;
    disc_set_user(g_cfg, port);
    pthread_mutex_unlock(&g_mu);
    api_notice_clear("fallback_port");
    shortcut_kick("sync");          /* deeplink follows the port */
    sse_publish("resync", "{\"reason\":\"port\"}");
}

void api_m2_start(void) {
    pthread_mutex_lock(&g_mu);
    disc_set_user(g_cfg, g_ctx.port);
    pthread_mutex_unlock(&g_mu);
    disc_on_change(on_disc_change);
    disc_on_netif(on_netif_change);
    netif_refresh();
    shortcut_kick("sync");          /* at every start (owner decision); idempotent */
    if (disc_start(g_ctx.quit)) lg("discovery: thread not started");
}

static void h_scan(http_conn_t *c, const http_req_t *r) {
    int full = 0;
    if (r->body_len) {
        jnode_t *b = body_json(c, r);
        if (!b) return;
        const char *m = jp_str(b, "mode", "quick");
        if (!strcmp(m, "full")) full = 1;
        else if (strcmp(m, "quick")) { jp_free(b); http_send_error_detail(c->fd, 422, "invalid", "mode: quick|full"); return; }
        jp_free(b);
    }
    registry_recheck_all();         /* "refresh": every tile now, whatever the scanner is doing */
    int busy = disc_request_scan(full);
    jbuf_t j; jb_init(&j);
    jb_obj_begin(&j); jb_kv_bool(&j, "ok", 1); jb_kv_bool(&j, "started", !busy); jb_kv_str(&j, "mode", full ? "full" : "quick");
    jb_key(&j, "scan"); disc_scan_json(&j); jb_obj_end(&j);
    send_jbuf(c->fd, 202, &j, NULL);
}

/* GET: status. POST {"action": "reinstall" | "remove"} -> 202, result in GET state "shortcut" */
static void h_shortcut(http_conn_t *c, const http_req_t *r) {
    if (!strcmp(r->method, "POST")) {
        jnode_t *b = body_json(c, r);
        if (!b) return;
        const char *a = jp_str(b, "action", "");
        const char *act = !strcmp(a, "reinstall") ? "force" : !strcmp(a, "remove") ? "remove" : NULL;
        jp_free(b);
        if (!act) { http_send_error_detail(c->fd, 422, "invalid", "action: reinstall|remove"); return; }
        shortcut_kick(act);
        registry_bump();
    }
    jbuf_t j; jb_init(&j);
    shortcut_status_json(&j);
    send_jbuf(c->fd, strcmp(r->method, "POST") ? 200 : 202, &j, NULL);
}
