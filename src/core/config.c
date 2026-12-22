/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "config.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* own ctype helpers: isalnum/isalpha are real imports on the PS5 libc and not in the verified import list */
static int c_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int c_digit(int c) { return c >= '0' && c <= '9'; }
static int c_alnum(int c) { return c_alpha(c) || c_digit(c); }


#define ERR(...) do { if (err && cap) snprintf(err, cap, __VA_ARGS__); return -1; } while (0)

void cfg_defaults(cfg_t *c) {
    memset(c, 0, sizeof *c);
    c->schema_version = CFG_SCHEMA;
    c->next_id = 1;
    cfg_settings_t *s = &c->s;
    s->port = 10000;
    strcpy(s->lang, "auto"); strcpy(s->theme, "dark"); strcpy(s->accent, "#4f8cff"); strcpy(s->tile_size, "m");
    strcpy(s->bg_kind, "color"); strcpy(s->bg_value, ""); strcpy(s->bg_fit, "cover");
    s->bg_dim = 0.4;
    s->bg_blur = 0; s->tile_alpha = 92; s->bg_scale = 100; strcpy(s->header_color, "auto"); strcpy(s->icon_source, "pm");
    s->hw_enabled = 1;
    s->health_interval_s = 5; s->scan_interval_s = 60; s->show_offline = 1;
}

static int one_of(const char *v, const char *const *set) { for (; *set; set++) if (!strcmp(v, *set)) return 1; return 0; }

/* string member into dst; missing -> untouched (partial) or def; wrong type/too long -> error */
static int get_s(const jnode_t *o, const char *k, char *dst, size_t dcap, int partial, const char *def, char *err, size_t cap) {
    const jnode_t *v = jp_get(o, k);
    if (!v) { if (!partial && def) snprintf(dst, dcap, "%s", def); return 0; }
    if (v->t == JN_NULL) { dst[0] = 0; return 0; }
    if (v->t != JN_STR) ERR("%s: expected string", k);
    if (v->slen >= dcap) ERR("%s: too long (max %zu)", k, dcap - 1);
    memcpy(dst, v->s, v->slen + 1);
    return 0;
}
static int get_i(const jnode_t *o, const char *k, int *dst, int lo, int hi, int partial, int def, char *err, size_t cap) {
    const jnode_t *v = jp_get(o, k);
    if (!v) { if (!partial) *dst = def; return 0; }
    if (!jp_is_int(v) || v->n < lo || v->n > hi) ERR("%s: expected integer %d..%d", k, lo, hi);
    *dst = (int)v->n;
    return 0;
}
static int get_b(const jnode_t *o, const char *k, int *dst, int partial, int def, char *err, size_t cap) {
    const jnode_t *v = jp_get(o, k);
    if (!v) { if (!partial) *dst = def; return 0; }
    if (v->t != JN_BOOL) ERR("%s: expected boolean", k);
    *dst = v->b;
    return 0;
}
static int get_ports(const jnode_t *o, const char *k, int *dst, int *n, char *err, size_t cap) {
    const jnode_t *v = jp_get(o, k);
    if (!v) return 0;
    if (v->t != JN_ARR || v->count > CFG_MAX_PORTS) ERR("%s: expected array of up to %d ports", k, CFG_MAX_PORTS);
    int i = 0;
    for (const jnode_t *e = v->child; e; e = e->next) {
        if (!jp_is_int(e) || e->n < 1 || e->n > 65535) ERR("%s: bad port", k);
        dst[i++] = (int)e->n;
    }
    *n = i;
    return 0;
}
/* {"en":"..","ru":".."} -> compact JSON; "" if absent */
static int get_name(const jnode_t *o, const char *k, char *dst, int partial, int required, char *err, size_t cap) {
    const jnode_t *v = jp_get(o, k);
    if (!v || v->t == JN_NULL) { if (required && !(partial && dst[0])) ERR("%s: required", k); if (!partial || v) dst[0] = 0; return 0; }
    if (v->t == JN_STR) {                                   /* plain string = English name */
        if (!v->slen || v->slen > 64) ERR("%s: 1..64 characters", k);
        jbuf_t j; jb_init(&j); jb_obj_begin(&j); jb_kv_str(&j, "en", v->s); jb_obj_end(&j);
        int ok = !j.oom && j.len < CFG_NAME_MAX;
        if (ok) memcpy(dst, j.buf, j.len + 1);
        jb_free(&j);
        if (!ok) ERR("%s: too long", k);
        return 0;
    }
    if (v->t != JN_OBJ || !v->count || v->count > 6) ERR("%s: expected object {lang: text}", k);
    int nonempty = 0;
    for (const jnode_t *e = v->child; e; e = e->next) {
        size_t kl = strlen(e->key);
        if (kl < 2 || kl > 5) ERR("%s: bad language key", k);
        for (size_t i = 0; i < kl; i++) if (!c_alpha((unsigned char)e->key[i]) && e->key[i] != '-') ERR("%s: bad language key", k);
        if (e->t != JN_STR || e->slen > 64) ERR("%s.%s: text up to 64 characters", k, e->key);
        if (e->slen) nonempty = 1;
    }
    if (!nonempty && required) ERR("%s: empty", k);
    jbuf_t j; jb_init(&j); jp_write(&j, v);
    int ok = !j.oom && j.len < CFG_NAME_MAX;
    if (ok) memcpy(dst, j.buf, j.len + 1);
    jb_free(&j);
    if (!ok) ERR("%s: too long", k);
    return 0;
}

int cfg_url_port(const char *url) {
    int def;
    const char *p;
    if (!strncmp(url, "http://", 7)) { def = 80; p = url + 7; }
    else if (!strncmp(url, "https://", 8)) { def = 443; p = url + 8; }
    else return -1;
    size_t n = strcspn(p, "/?#");
    if (!n) return -1;
    const char *colon = NULL;
    for (size_t i = 0; i < n; i++) if (p[i] == ':') colon = p + i;
    if (p[0] == '[') { const char *rb = memchr(p, ']', n); if (!rb) return -1; if (colon && colon < rb) colon = NULL; }
    if (!colon) return def;
    int port = 0;
    for (const char *q = colon + 1; q < p + n; q++) { if (!c_digit((unsigned char)*q)) return -1; port = port * 10 + (*q - '0'); if (port > 65535) return -1; }
    return port >= 1 ? port : -1;
}

static int valid_url(const char *u) {
    if (cfg_url_port(u) < 0) return 0;
    for (const unsigned char *p = (const unsigned char *)u; *p; p++) if (*p <= 0x20 || *p == '"' || *p == '<' || *p == '>' || *p == '\\') return 0;
    return 1;
}

/* color: "" or #rrggbb; pattern: [a-z0-9-]{1,40}; upload: b<N>.jpg|png (media.c names) */
static int bg_value_ok(const char *kind, const char *v) {
    size_t n = strlen(v);
    if (!strcmp(kind, "color")) return !n || (n == 7 && v[0] == '#' && strspn(v + 1, "0123456789abcdefABCDEF") == 6);
    if (!n || n > 40) return 0;
    if (!strcmp(kind, "upload")) {
        size_t k = strspn(v, "abcdefghijklmnopqrstuvwxyz0123456789_-");
        return k > 0 && (!strcmp(v + k, ".jpg") || !strcmp(v + k, ".png"));
    }
    return strspn(v, "abcdefghijklmnopqrstuvwxyz0123456789-") == n;
}

int cfg_settings_from_json(cfg_settings_t *s, const jnode_t *o, int partial, char *err, size_t cap) {
    static const char *const langs[] = { "auto", "en", "ru", NULL }, *const themes[] = { "dark", "light", "auto", NULL },
        *const sizes[] = { "s", "m", "l", NULL }, *const kinds[] = { "color", "pattern", "upload", NULL },
        *const fits[] = { "cover", "contain", "tile", NULL };
    if (!o || o->t != JN_OBJ) ERR("settings: expected object");
    cfg_settings_t d; cfg_t tmp; cfg_defaults(&tmp); d = tmp.s;
    if (get_i(o, "port", &s->port, 1, 65535, partial, d.port, err, cap)) return -1;
    if (get_s(o, "lang", s->lang, sizeof s->lang, partial, d.lang, err, cap) || !one_of(s->lang, langs)) ERR("lang: auto|en|ru");
    if (get_s(o, "theme", s->theme, sizeof s->theme, partial, d.theme, err, cap) || !one_of(s->theme, themes)) ERR("theme: dark|light|auto");
    if (get_s(o, "accent", s->accent, sizeof s->accent, partial, d.accent, err, cap)) return -1;
    if (s->accent[0] != '#' || strlen(s->accent) != 7 || strspn(s->accent + 1, "0123456789abcdefABCDEF") != 6) ERR("accent: #rrggbb");
    if (get_s(o, "tile_size", s->tile_size, sizeof s->tile_size, partial, d.tile_size, err, cap) || !one_of(s->tile_size, sizes)) ERR("tile_size: s|m|l");
    if (get_i(o, "health_interval_s", &s->health_interval_s, 2, 300, partial, d.health_interval_s, err, cap)) return -1;
    if (get_i(o, "scan_interval_s", &s->scan_interval_s, 10, 3600, partial, d.scan_interval_s, err, cap)) return -1;
    if (get_b(o, "show_offline", &s->show_offline, partial, d.show_offline, err, cap)) return -1;
    if (get_b(o, "hw_enabled", &s->hw_enabled, partial, d.hw_enabled, err, cap)) return -1;
    const jnode_t *bg = jp_get(o, "background");
    if (bg) {
        if (bg->t != JN_OBJ) ERR("background: expected object");
        if (get_s(bg, "kind", s->bg_kind, sizeof s->bg_kind, partial, d.bg_kind, err, cap)) ERR("background.kind");
        if (get_s(bg, "value", s->bg_value, sizeof s->bg_value, partial, "", err, cap)) return -1;
        /* built-in photos were removed (schema 2): a stored/imported/old-UI "builtin" becomes the default pattern */
        if (!strcmp(s->bg_kind, "builtin")) { strcpy(s->bg_kind, "pattern"); strcpy(s->bg_value, CFG_DEFAULT_PATTERN); }
        if (!one_of(s->bg_kind, kinds)) ERR("background.kind: color|pattern|upload");
        if (get_s(bg, "fit", s->bg_fit, sizeof s->bg_fit, partial, d.bg_fit, err, cap) || !one_of(s->bg_fit, fits)) ERR("background.fit");
        const jnode_t *dim = jp_get(bg, "dim");
        if (dim) { if (dim->t != JN_NUM || dim->n < 0 || dim->n > 0.9) ERR("background.dim: 0..0.9"); s->bg_dim = dim->n; }
        if (get_i(bg, "blur", &s->bg_blur, 0, 20, partial, d.bg_blur, err, cap)) return -1;
        if (get_i(bg, "scale", &s->bg_scale, 50, 300, partial, d.bg_scale, err, cap)) return -1;
        if (!bg_value_ok(s->bg_kind, s->bg_value)) ERR("background.value does not fit kind %s", s->bg_kind);
    }
    if (get_i(o, "tile_alpha", &s->tile_alpha, 40, 100, partial, d.tile_alpha, err, cap)) return -1;
    if (get_s(o, "header_color", s->header_color, sizeof s->header_color, partial, d.header_color, err, cap)) return -1;
    if (strcmp(s->header_color, "auto") && (s->header_color[0] != '#' || strlen(s->header_color) != 7 ||
        strspn(s->header_color + 1, "0123456789abcdefABCDEF") != 6)) ERR("header_color: auto|#rrggbb");
    if (get_s(o, "icon_source", s->icon_source, sizeof s->icon_source, partial, d.icon_source, err, cap)) return -1;
    if (strcmp(s->icon_source, "pm") && strcmp(s->icon_source, "builtin")) ERR("icon_source: pm|builtin");
    const jnode_t *sc = jp_get(o, "scan");
    if (sc) {
        if (sc->t != JN_OBJ) ERR("scan: expected object");
        if (get_ports(sc, "extra_ports", s->extra_ports, &s->nextra, err, cap)) return -1;
        if (get_ports(sc, "exclude_ports", s->exclude_ports, &s->nexclude, err, cap)) return -1;
    }
    return 0;
}

static int valid_id(const char *s, size_t max) {
    size_t n = strlen(s);
    if (!n || n >= max) return 0;
    for (size_t i = 0; i < n; i++) if (!c_alnum((unsigned char)s[i]) && !strchr(":_.-", s[i])) return 0;
    return 1;
}

int cfg_tile_from_json(cfg_tile_t *t, const jnode_t *o, int partial, char *err, size_t cap) {
    if (!o || o->t != JN_OBJ) ERR("tile: expected object");
    if (get_s(o, "signatureId", t->sig, sizeof t->sig, partial, "", err, cap)) return -1;
    int manual = !t->sig[0] && cfg_tile_manual(t);     /* edits of found services may leave everything empty */
    if (get_name(o, "name", t->name, partial, manual, err, cap)) return -1;
    if (get_s(o, "url", t->url, sizeof t->url, partial, "", err, cap)) return -1;
    if (manual && !t->url[0]) {
        /* port-only tile (e.g. a pinned unknown TCP service): the URL is built from {host} = this page's address,
           so it never depends on the interface address being known when the tile was made */
        const jnode_t *ck0 = jp_get(o, "check");
        const jnode_t *cp = ck0 && ck0->t == JN_OBJ ? jp_get(ck0, "port") : NULL;
        int port = jp_is_int(cp) && cp->n >= 1 && cp->n <= 65535 ? (int)cp->n : partial ? t->check_port : 0;
        if (port < 1 || port > 65535) ERR("url: required");
        snprintf(t->url, sizeof t->url, "http://{host}:%d/", port);
    }
    if (t->url[0] && !valid_url(t->url)) ERR("url: http://host[:port]/path ({host} = address of this page)");
    if (get_s(o, "icon", t->icon, sizeof t->icon, partial, "", err, cap)) return -1;
    if (strspn(t->icon, "abcdefghijklmnopqrstuvwxyz0123456789:._-") != strlen(t->icon) || strstr(t->icon, "..")) ERR("icon: glyph:<name>, upload:<file> or a signature icon id");
    if (get_s(o, "pm_id", t->pm_id, sizeof t->pm_id, partial, "", err, cap)) return -1;
    if (get_b(o, "hidden", &t->hidden, partial, 0, err, cap)) return -1;
    if (get_i(o, "order", &t->order, 0, 100000, partial, 0, err, cap)) return -1;
    if (get_s(o, "groupId", t->group, sizeof t->group, partial, "", err, cap)) return -1;
    const jnode_t *ck = jp_get(o, "check");
    if (ck && ck->t != JN_NULL) {
        if (ck->t != JN_OBJ) ERR("check: expected object");
        char type[8] = "";
        const char *cur = t->check_type == CHECK_HTTP ? "http" : "none";
        if (get_s(ck, "type", type, sizeof type, 1, NULL, err, cap)) return -1;
        if (!type[0]) snprintf(type, sizeof type, "%s", partial ? cur : (t->url[0] ? "http" : "none"));
        if (!strcmp(type, "http")) t->check_type = CHECK_HTTP;
        else if (!strcmp(type, "tcp")) t->check_type = CHECK_HTTP;     /* removed type: migrated */
        else if (!strcmp(type, "none")) t->check_type = CHECK_NONE;
        else ERR("check.type: http|none");
        int urlp = t->url[0] ? cfg_url_port(t->url) : -1;
        if (get_i(ck, "port", &t->check_port, 1, 65535, partial && t->check_port, urlp > 0 ? urlp : 80, err, cap)) return -1;
        if (get_s(ck, "path", t->check_path, sizeof t->check_path, partial, "/", err, cap)) return -1;
        if (!t->check_path[0]) strcpy(t->check_path, "/");
        if (t->check_path[0] != '/' || strpbrk(t->check_path, " \r\n\t")) ERR("check.path: must start with /");
        const jnode_t *ex = jp_get(ck, "expect");
        if (ex) {
            if (ex->t != JN_ARR || ex->count > 8) ERR("check.expect: up to 8 status codes");
            t->nexpect = 0;
            for (const jnode_t *e = ex->child; e; e = e->next) {
                if (!jp_is_int(e) || e->n < 100 || e->n > 599) ERR("check.expect: status 100..599");
                t->expect[t->nexpect++] = (int)e->n;
            }
        } else if (!partial) t->nexpect = 0;
    } else if (!partial || (ck && ck->t == JN_NULL) || (jp_get(o, "url") && !t->check_port)) {   /* default: http check on the URL's port */
        int urlp = t->url[0] ? cfg_url_port(t->url) : -1;
        t->check_type = urlp > 0 ? CHECK_HTTP : CHECK_NONE;
        t->check_port = urlp > 0 ? urlp : 0;
        strcpy(t->check_path, "/");
        t->nexpect = 0;
    }
    return 0;
}

int cfg_tile_manual(const cfg_tile_t *t) {
    return strncmp(t->id, "sig:", 4) && strncmp(t->id, "unk:", 4) && strncmp(t->id, "self:", 5);
}
int cfg_tile_edited(const cfg_tile_t *t) {
    return t->name[0] || t->url[0] || t->icon[0] || t->pm_id[0] || t->check_type != CHECK_NONE || t->check_port > 0;
}

int cfg_tile_find(const cfg_t *c, const char *id) {
    for (int i = 0; i < c->ntiles; i++) if (!strcmp(c->tiles[i].id, id)) return i;
    return -1;
}

static jnode_t *mk(jtype_t t, const char *key) {
    jnode_t *n = calloc(1, sizeof *n);
    if (n) { n->t = t; n->key = key ? strdup(key) : NULL; }
    return n;
}

/* v0 = pre-release layout: no schema_version, settings at top level, tile "name" a plain string, "title" for name */
int cfg_migrate(jnode_t *root) {
    if (!root || root->t != JN_OBJ) return -1;
    const jnode_t *sv = jp_get(root, "schema_version");
    int v = sv ? (jp_is_int(sv) ? (int)sv->n : -1) : 0;
    if (v < 0) return -1;
    if (v > CFG_SCHEMA) return -2;
    int from = v;
    if (v == 0) {
        jnode_t *settings = (jnode_t *)jp_get(root, "settings");
        if (!settings) {                         /* move known top-level settings into "settings" */
            static const char *const keys[] = { "port", "lang", "theme", "accent", "tile_size", NULL };
            settings = mk(JN_OBJ, "settings");
            if (!settings) return -1;
            jnode_t **pp = &root->child;
            while (*pp) {
                jnode_t *c = *pp;
                if (one_of(c->key, keys)) {
                    *pp = c->next; c->next = settings->child; settings->child = c; settings->count++; root->count--;
                } else pp = &c->next;
            }
            settings->next = root->child; root->child = settings; root->count++;
        }
        jnode_t *tiles = (jnode_t *)jp_get(root, "tiles");
        if (tiles && tiles->t == JN_ARR)
            for (jnode_t *t = tiles->child; t; t = t->next) {
                if (t->t != JN_OBJ) continue;
                for (jnode_t *m = t->child; m; m = m->next) if (!strcmp(m->key, "title")) { free(m->key); m->key = strdup("name"); }
            }
        jnode_t *svn = mk(JN_NUM, "schema_version");
        if (!svn) return -1;
        svn->n = 1; svn->next = root->child; root->child = svn; root->count++;
        v = 1;
    }
    if (v == 1) {   /* 1 -> 2: background.scale and header_color get defaults; kind "builtin" (removed photos) is
                       mapped to the default pattern by cfg_settings_from_json (also covers PUT/import from old UIs) */
        jnode_t *svn = (jnode_t *)jp_get(root, "schema_version");
        if (svn) svn->n = 2;
        v = 2;
    }
    return from;
}

int cfg_groups_from_json(cfg_t *c, const jnode_t *g, char *err, size_t cap) {
    if (g->t != JN_ARR || g->count > CFG_MAX_GROUPS) ERR("groups: expected array of up to %d", CFG_MAX_GROUPS);
    c->ngroups = 0;
    for (const jnode_t *e = g->child; e; e = e->next) {
        cfg_group_t *gr = &c->groups[c->ngroups];
        memset(gr, 0, sizeof *gr);
        if (e->t != JN_OBJ) ERR("groups[%d]: expected object", c->ngroups);
        if (get_s(e, "id", gr->id, sizeof gr->id, 0, "", err, cap) || !valid_id(gr->id, sizeof gr->id)) ERR("groups[%d].id", c->ngroups);
        if (get_name(e, "name", gr->name, 0, 1, err, cap)) return -1;
        if (get_i(e, "order", &gr->order, 0, 100000, 0, c->ngroups, err, cap)) return -1;
        if (get_b(e, "collapsed", &gr->collapsed, 0, 0, err, cap)) return -1;
        c->ngroups++;
    }
    for (int i = 0; i < c->ntiles; i++) {
        int k = 0;
        while (k < c->ngroups && strcmp(c->groups[k].id, c->tiles[i].group)) k++;
        if (k == c->ngroups) c->tiles[i].group[0] = 0;
    }
    return 0;
}

int cfg_from_json(cfg_t *c, jnode_t *root, char *err, size_t cap) { return cfg_from_json_ex(c, root, err, cap, NULL, 0); }

int cfg_from_json_ex(cfg_t *c, jnode_t *root, char *err, size_t cap, char *skipped, size_t scap) {
    if (skipped && scap) skipped[0] = 0;
    int mv = cfg_migrate(root);
    if (mv == -2) ERR("config schema is newer than this ps5-dash (%d > %d)", (int)jp_num(root, "schema_version", 0), CFG_SCHEMA);
    if (mv < 0) ERR("config: expected object with integer schema_version");
    cfg_defaults(c);
    const jnode_t *rev = jp_get(root, "rev");
    if (rev && (!jp_is_int(rev) || rev->n < 0)) ERR("rev: expected integer >= 0");
    c->rev = rev ? (long)rev->n : 0;
    const jnode_t *nid = jp_get(root, "next_id");
    if (jp_is_int(nid) && nid->n > 0 && nid->n < 1e9) c->next_id = (int)nid->n;
    const jnode_t *s = jp_get(root, "settings");
    if (s && cfg_settings_from_json(&c->s, s, 0, err, cap)) return -1;
    const jnode_t *g = jp_get(root, "groups");
    if (g && cfg_groups_from_json(c, g, err, cap)) return -1;
    const jnode_t *t = jp_get(root, "tiles");
    if (t && (t->t != JN_ARR || t->count > CFG_MAX_TILES)) ERR("tiles: expected array of up to %d", CFG_MAX_TILES);
    int ti = 0;
    for (const jnode_t *e = t ? t->child : NULL; e; e = e->next) {
        cfg_tile_t *tl = &c->tiles[c->ntiles];
        char sub[160], why[200] = "";
        int idx = ti++;
        memset(tl, 0, sizeof *tl);
        if (get_s(e, "id", tl->id, sizeof tl->id, 0, "", sub, sizeof sub) || !valid_id(tl->id, sizeof tl->id)) snprintf(why, sizeof why, "tiles[%d].id", idx);
        else if (cfg_tile_find(c, tl->id) >= 0) snprintf(why, sizeof why, "tiles[%d].id: duplicate %s", idx, tl->id);
        else if (cfg_tile_from_json(tl, e, 0, sub, sizeof sub)) snprintf(why, sizeof why, "tiles[%d] (%s): %s", idx, tl->id, sub);
        if (why[0]) {
            /* lenient load: one bad tile must not throw the whole config away; it is dropped with a notice */
            if (!skipped) ERR("%s", why);
            size_t l = strlen(skipped);
            if (l + 8 < scap) snprintf(skipped + l, scap - l, "%s%s", l ? "; " : "", why);
            memset(tl, 0, sizeof *tl);
            continue;
        }
        unsigned u;
        if (sscanf(tl->id, "man:u%u", &u) == 1 && (int)u >= c->next_id) c->next_id = (int)u + 1;
        c->ntiles++;
    }
    return 0;
}

static void kv_name(jbuf_t *j, const char *k, const char *name) { jb_kv_raw(j, k, name[0] ? name : NULL); }
static void kv_ports(jbuf_t *j, const char *k, const int *p, int n) {
    jb_key(j, k); jb_arr_begin(j);
    for (int i = 0; i < n; i++) { jb_val_comma(j); jb_printf(j, "%d", p[i]); }
    jb_arr_end(j);
}

void cfg_settings_json(jbuf_t *j, const cfg_settings_t *s) {
    jb_obj_begin(j);
    jb_kv_int(j, "port", s->port);
    jb_kv_str(j, "lang", s->lang); jb_kv_str(j, "theme", s->theme); jb_kv_str(j, "accent", s->accent);
    jb_kv_str(j, "tile_size", s->tile_size);
    jb_key(j, "background"); jb_obj_begin(j);
    jb_kv_str(j, "kind", s->bg_kind); jb_kv_str(j, "value", s->bg_value); jb_kv_str(j, "fit", s->bg_fit);
    jb_key(j, "dim"); jb_printf(j, "%.2f", s->bg_dim); j->need_comma = 1;
    jb_kv_int(j, "blur", s->bg_blur); jb_kv_int(j, "scale", s->bg_scale);
    jb_obj_end(j);
    jb_kv_int(j, "tile_alpha", s->tile_alpha); jb_kv_str(j, "header_color", s->header_color); jb_kv_str(j, "icon_source", s->icon_source);
    jb_kv_int(j, "health_interval_s", s->health_interval_s); jb_kv_int(j, "scan_interval_s", s->scan_interval_s);
    jb_kv_bool(j, "show_offline", s->show_offline);
    jb_kv_bool(j, "hw_enabled", s->hw_enabled);
    jb_key(j, "scan"); jb_obj_begin(j);
    kv_ports(j, "extra_ports", s->extra_ports, s->nextra); kv_ports(j, "exclude_ports", s->exclude_ports, s->nexclude);
    jb_obj_end(j);
    jb_obj_end(j);
}

void cfg_tile_json(jbuf_t *j, const cfg_tile_t *t) {
    jb_obj_begin(j);
    jb_kv_str(j, "id", t->id);
    jb_kv_str(j, "signatureId", t->sig[0] ? t->sig : NULL);
    kv_name(j, "name", t->name);
    jb_kv_str(j, "url", t->url); jb_kv_str(j, "icon", t->icon[0] ? t->icon : NULL);
    if (t->check_type == CHECK_NONE && t->check_port <= 0) jb_kv_raw(j, "check", NULL);   /* automatic */
    else {
    jb_key(j, "check"); jb_obj_begin(j);
    jb_kv_str(j, "type", t->check_type == CHECK_HTTP ? "http" : "none"); jb_kv_int(j, "port", t->check_port); jb_kv_str(j, "path", t->check_path);
    kv_ports(j, "expect", t->expect, t->nexpect);
    jb_obj_end(j);
    }
    jb_kv_str(j, "pm_id", t->pm_id[0] ? t->pm_id : NULL);
    jb_kv_bool(j, "hidden", t->hidden); jb_kv_int(j, "order", t->order);
    jb_kv_str(j, "groupId", t->group[0] ? t->group : NULL);
    jb_obj_end(j);
}

void cfg_write_json(jbuf_t *j, const cfg_t *c) {
    jb_obj_begin(j);
    jb_kv_int(j, "schema_version", CFG_SCHEMA);
    jb_kv_int(j, "rev", c->rev);
    jb_kv_int(j, "next_id", c->next_id);
    jb_key(j, "settings"); cfg_settings_json(j, &c->s);
    jb_key(j, "groups"); jb_arr_begin(j);
    for (int i = 0; i < c->ngroups; i++) {
        const cfg_group_t *g = &c->groups[i];
        jb_val_comma(j); jb_obj_begin(j);
        jb_kv_str(j, "id", g->id); kv_name(j, "name", g->name); jb_kv_int(j, "order", g->order); jb_kv_bool(j, "collapsed", g->collapsed);
        jb_obj_end(j);
    }
    jb_arr_end(j);
    jb_key(j, "tiles"); jb_arr_begin(j);
    for (int i = 0; i < c->ntiles; i++) { jb_val_comma(j); cfg_tile_json(j, &c->tiles[i]); }
    jb_arr_end(j);
    jb_obj_end(j);
}

static char *read_file(const char *path, size_t *len, size_t max) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *b = malloc(max + 1);
    size_t n = b ? fread(b, 1, max + 1, f) : 0;
    fclose(f);
    if (!b || n > max) { free(b); errno = EFBIG; return NULL; }
    b[n] = 0; *len = n;
    return b;
}

/* 0 ok, 1 missing, -1 invalid (why in err), -2 newer */
static int load_one(const char *path, cfg_t *c, char *err, size_t cap, char *skipped, size_t scap) {
    size_t n;
    char *b = read_file(path, &n, 512 * 1024);
    if (!b) { if (errno == ENOENT) return 1; snprintf(err, cap, "read failed (errno %d)", errno); return -1; }
    jnode_t *root = jp_parse(b, n, err, cap);
    free(b);
    if (!root) return -1;
    int newer = cfg_migrate(root) == -2;
    int rc = newer ? -2 : cfg_from_json_ex(c, root, err, cap, skipped, scap);
    jp_free(root);
    return rc;
}

static void copy_file(const char *from, const char *to) {
    size_t n;
    char *b = read_file(from, &n, 512 * 1024);
    if (!b) return;
    int fd = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) { ssize_t w = write(fd, b, n); (void)w; close(fd); }
    free(b);
}

int cfg_load(const char *dir, cfg_t *c, char *notice, size_t cap) {
    char path[256], bak[256], why[200] = "", why2[200] = "", skip[240] = "", skip2[8];
    snprintf(path, sizeof path, "%s/config.json", dir);
    snprintf(bak, sizeof bak, "%s/config.json.bak", dir);
    if (notice && cap) notice[0] = 0;
    int rc = load_one(path, c, why, sizeof why, skip, sizeof skip);
    if (rc == 0 && skip[0]) {
        char broken[256];
        snprintf(broken, sizeof broken, "%s/config.json.broken", dir);
        copy_file(path, broken);
        if (notice) snprintf(notice, cap, "config.json: dropped %s; the rest kept, original saved as config.json.broken", skip);
        return CFG_REPAIRED;
    }
    if (rc == 0) return CFG_LOADED;
    if (rc == -2) {
        cfg_defaults(c);
        if (notice) snprintf(notice, cap, "config.json is from a newer ps5-dash; defaults used, file left untouched");
        return CFG_NEWER;
    }
    int brc = load_one(bak, c, why2, sizeof why2, skip2, sizeof skip2);
    if (rc == 1 && brc != 0) { cfg_defaults(c); return CFG_DEFAULTS; }
    if (rc == -1) {
        char broken[256];
        snprintf(broken, sizeof broken, "%s/config.json.broken", dir);
        rename(path, broken);
    }
    if (brc == 0) {
        if (notice) snprintf(notice, cap, "config.json %s; restored from config.json.bak", rc == 1 ? "missing" : why);
        return CFG_FROM_BAK;
    }
    cfg_defaults(c);
    if (notice) snprintf(notice, cap, "config.json invalid (%s), saved as config.json.broken; defaults used", why);
    return CFG_BROKEN;
}

int cfg_save(const char *dir, const cfg_t *c, char *err, size_t cap) {
    char path[256], tmp[256], bak[256];
    snprintf(path, sizeof path, "%s/config.json", dir);
    snprintf(tmp, sizeof tmp, "%s/config.json.tmp", dir);
    snprintf(bak, sizeof bak, "%s/config.json.bak", dir);
    jbuf_t j; jb_init(&j);
    cfg_write_json(&j, c);
    jb_puts(&j, "\n");
    if (j.oom) { jb_free(&j); errno = ENOMEM; ERR("serialize: out of memory"); }
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { int e = errno; jb_free(&j); errno = e; ERR("open %s (errno %d)", tmp, e); }
    size_t off = 0;
    while (off < j.len) {
        ssize_t w = write(fd, j.buf + off, j.len - off);
        if (w < 0) { if (errno == EINTR) continue; int e = errno; close(fd); unlink(tmp); jb_free(&j); errno = e; ERR("write (errno %d)", e); }
        off += (size_t)w;
    }
    jb_free(&j);
    if (fsync(fd) || close(fd)) { int e = errno; unlink(tmp); errno = e; ERR("fsync (errno %d)", e); }
    if (!access(path, F_OK)) rename(path, bak);   /* previous version -> .bak (cfg_load falls back to it) */
    if (rename(tmp, path)) { int e = errno; errno = e; ERR("rename (errno %d)", e); }
    int dfd = open(dir, O_RDONLY);
    if (dfd >= 0) { fsync(dfd); close(dfd); }
    return 0;
}
