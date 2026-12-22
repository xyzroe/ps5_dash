/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Launch / stop part of api.c (included there): POST tiles/{id}/launch and /stop. Works for every tile, from the
   config or found by the scanner. */

/* effective tile + health by id; 0 = no such tile */
static int life_tile(const char *id, cfg_tile_t *t, health_t *h, int *has, char *pat, size_t cap) {
    static cfg_tile_t dt; static disc_meta_t dm;      /* under g_mu */
    pthread_mutex_lock(&g_mu);
    int idx = cfg_tile_find(g_cfg, id);
    const cfg_tile_t *raw = idx >= 0 ? &g_cfg->tiles[idx] : disc_get(g_cfg, id, &dt, &dm) ? &dt : NULL;
    if (raw) { registry_resolve(raw, t); registry_sig_process(raw->sig, pat, cap); }
    pthread_mutex_unlock(&g_mu);
    memset(h, 0, sizeof *h);
    *has = raw && registry_health(id, h);
    return raw != NULL;
}

/* POST tiles/{id}/launch [?slot=<slot key>] -> Payload Manager task (pldmgr.c), the tile becomes "starting" */
static void tile_pm_launch(http_conn_t *c, const http_req_t *r, const char *id) {
    char slot[128] = "", task[16] = "", pat[96] = "";
    cfg_tile_t t; health_t h; int has;
    http_query_get(r->query, "slot", slot, sizeof slot);
    if (!life_tile(id, &t, &h, &has, pat, sizeof pat)) { http_send_error_detail(c->fd, 404, "no_such_tile", id); return; }
    if (life_stopping(id) || (has && (h.phase == HP_STARTING || h.phase == HP_STOPPING))) { http_send_error(c->fd, 409, "busy"); return; }
    const char *err = NULL;
    int code = pldmgr_launch(id, t.pm_id, has && h.state == HS_ONLINE, slot, task, sizeof task, &err);
    if (code == 202) {
        char d[96]; snprintf(d, sizeof d, "{\"ok\":true,\"task\":\"%s\"}", task);
        http_send_json(c->fd, 202, d);
    } else http_send_error(c->fd, code, err ? err : "internal_error");
}

/* POST tiles/{id}/stop: end the payload's process (pstop.h, life.h). 200 {"ok":true,"stopped":N,"stuck":N,
   "already":bool}; 202 {"ok":true,"stopping":true} when it takes longer (result: SSE task + tile state);
   409 not_stoppable | busy | no_process | stop_unavailable | stop_refused; 500 stop_failed */
static void tile_stop(http_conn_t *c, const char *id) {
    char pat[96] = "";
    cfg_tile_t t; health_t h; int has;
    if (!life_tile(id, &t, &h, &has, pat, sizeof pat)) { http_send_error_detail(c->fd, 404, "no_such_tile", id); return; }
    if (!pstop_allowed(pat)) { http_send_error(c->fd, 409, "not_stoppable"); return; }
    pstop_res_t r;
    int rc = life_stop(id, pat, t.check_type == CHECK_HTTP ? t.check_port : 0, t.check_path, LIFE_STOP_WAIT_MS, &r);
    if (rc < 0) http_send_error(c->fd, 409, "busy");
    else if (!rc) http_send_json(c->fd, 202, "{\"ok\":true,\"stopping\":true}");
    else if (r.err) http_send_error(c->fd, strcmp(r.err, "stop_failed") ? 409 : 500, r.err);
    else {
        char d[96]; snprintf(d, sizeof d, "{\"ok\":true,\"stopped\":%d,\"stuck\":%d,\"already\":%s}", r.stopped, r.stuck, r.matched ? "false" : "true");
        http_send_json(c->fd, 200, d);
    }
}
