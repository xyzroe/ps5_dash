/* SPDX-License-Identifier: GPL-3.0-or-later */
/* M2 part of api.c (included there; kept apart so parallel branches touch api.c as little as possible):
   discovered tiles in GET state, POST scan, POST discovered/{id}/pin, GET/POST shortcut. */

static void disc_meta_json(jbuf_t *j, const disc_meta_t *m) {
    jb_key(j, "discovery"); jb_obj_begin(j);
    jb_kv_int(j, "port", m->port);
    jb_kv_str(j, "kind", m->kind == PR_HTTP ? "http" : m->kind == PR_BANNER ? "banner" : "tcp");
    jb_kv_bool(j, "unknown", m->unknown); jb_kv_bool(j, "new", m->is_new);
    if (m->self) jb_kv_bool(j, "self", 1);
    jb_kv_bool(j, "inactive", m->inactive); jb_kv_bool(j, "present", m->present);
    jb_kv_str(j, "title", m->title[0] ? m->title : NULL);
    jb_kv_str(j, "guess", m->guess[0] ? m->guess : NULL);
    if (m->system) jb_kv_bool(j, "system", 1);
    jb_kv_int(j, "firstSeen", m->first_seen); jb_kv_int(j, "lastSeen", m->last_seen);
    jb_obj_end(j);
}

static cfg_tile_t g_dt[DISC_MAX];        /* under g_mu */
static disc_meta_t g_dm[DISC_MAX];

static void disc_tiles_json(jbuf_t *j) {   /* g_mu held */
    int n = disc_tiles(g_cfg, g_dt, g_dm, DISC_MAX);
    for (int i = 0; i < n; i++) { jb_val_comma(j); tile_runtime_json(j, &g_dt[i], &g_dm[i]); }
}

static int extra_tiles(const cfg_t *c, cfg_tile_t *out, int max) {   /* from registry_sync, g_mu held */
    static disc_meta_t m[DISC_MAX];
    return disc_tiles(c, out, m, max < DISC_MAX ? max : DISC_MAX);
}

/* discovery found/lost services: new health entries, clients reload the state */
static void on_disc_change(void) {
    pthread_mutex_lock(&g_mu);
    registry_sync(g_cfg);
    pthread_mutex_unlock(&g_mu);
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

/* POST /api/v1/discovered/{id}/pin [{"signatureId": "..."}]: a found tile becomes a config tile (pinned, stays when
   offline). For an unknown port signatureId says "this is ..."; without it a manual tile is created. */
static void h_discovered(http_conn_t *c, const http_req_t *r) {
    char raw[200], id[64], action[24] = "";
    snprintf(raw, sizeof raw, "%s", r->path + strlen("/api/v1/discovered/"));
    char *slash = strchr(raw, '/');
    if (slash) { *slash = 0; snprintf(action, sizeof action, "%s", slash + 1); }
    if (http_url_decode(raw, strlen(raw), id, sizeof id) <= 0 || strcmp(action, "pin")) { http_send_error(c->fd, 404, "not_found"); return; }
    jnode_t *b = r->body_len ? body_json(c, r) : NULL;
    if (r->body_len && !b) return;
    const char *want_sig = jp_str(b, "signatureId", NULL);
    pthread_mutex_lock(&g_mu);
    cfg_tile_t t; disc_meta_t m;
    cfg_t *nc = NULL;
    if (!disc_get(g_cfg, id, &t, &m)) http_send_error_detail(c->fd, 404, "no_such_tile", id);
    else if (g_cfg->ntiles >= CFG_MAX_TILES) http_send_error_detail(c->fd, 409, "too_many_tiles", "64 tiles max");
    else if ((nc = cfg_copy())) {
        cfg_tile_t nt = t;
        nt.pinned = 1; nt.hidden = 0; nt.order = g_cfg->ntiles;
        if (want_sig && *want_sig) {
            snprintf(nt.sig, sizeof nt.sig, "%s", want_sig);
            nt.url[0] = 0; nt.check_type = CHECK_HTTP; strcpy(nt.check_path, "/");   /* on the found port */
            cfg_tile_t probe; registry_resolve(&nt, &probe);
            if (!probe.name[0]) { http_send_error_detail(c->fd, 422, "invalid", "unknown signatureId"); free(nc); nc = NULL; }
            snprintf(nt.id, sizeof nt.id, "sig:%.35s", want_sig);
        } else if (!nt.sig[0]) {
            char nm[96]; snprintf(nm, sizeof nm, "{\"en\":\"Service :%d\",\"ru\":\"Сервис :%d\"}", m.port, m.port);
            snprintf(nt.name, sizeof nt.name, "%s", nm);
            snprintf(nt.id, sizeof nt.id, "man:u%d", nc->next_id++);
            /* a TCP-only service has no url: a manual tile needs one (12.60: such a tile broke the whole config);
               {host} = the address the page is opened with, so no interface address is needed here */
            if (!nt.url[0]) snprintf(nt.url, sizeof nt.url, "http://{host}:%d/", m.port);
        }
        if (nc && cfg_tile_find(nc, nt.id) >= 0) { http_send_error_detail(c->fd, 409, "duplicate", nt.id); free(nc); nc = NULL; }
        if (nc) {
            nc->tiles[nc->ntiles++] = nt;
            if (!commit(c, nc)) { lg("tiles: pinned %s as %s", id, nt.id); send_tile(c, 201, g_cfg->ntiles - 1); }
        }
    }
    pthread_mutex_unlock(&g_mu);
    free(nc);
    jp_free(b);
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
