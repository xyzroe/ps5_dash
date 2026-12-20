/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "media.h"
#include "api.h"
#include "log.h"
#include "registry.h"
#include "sse.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_dir[192];
/* own ctype helpers: keep the ELF's import list unchanged (scripts/allowed-imports.txt) */
static int c_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
static int c_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int c_lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;   /* name allocation + file writes */

/* ---- validation (pure) ---- */
static unsigned be16(const unsigned char *p) { return (unsigned)p[0] << 8 | p[1]; }
static unsigned be32(const unsigned char *p) { return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3]; }

int media_sniff(const unsigned char *d, size_t n, int *w, int *h) {
    *w = *h = 0;
    static const unsigned char png[8] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };
    if (n >= 33 && !memcmp(d, png, 8) && !memcmp(d + 12, "IHDR", 4)) {
        *w = (int)be32(d + 16); *h = (int)be32(d + 20);
        if (*w <= 0 || *h <= 0) return MT_NONE;
        if (n < 45 || memcmp(d + n - 8, "IEND", 4)) return MT_NONE;   /* truncated */
        return MT_PNG;
    }
    if (n >= 4 && d[0] == 0xff && d[1] == 0xd8 && d[2] == 0xff) {
        size_t i = 2;
        while (i + 9 < n) {
            if (d[i] != 0xff) return MT_NONE;
            unsigned m = d[i + 1];
            if (m == 0xff) { i++; continue; }
            if (m == 0xd8 || (m >= 0xd0 && m <= 0xd7) || m == 0x01) { i += 2; continue; }
            unsigned len = be16(d + i + 2);
            if (len < 2) return MT_NONE;
            if ((m >= 0xc0 && m <= 0xcf) && m != 0xc4 && m != 0xc8 && m != 0xcc) {
                *h = (int)be16(d + i + 5); *w = (int)be16(d + i + 7);
                return *w > 0 && *h > 0 ? MT_JPEG : MT_NONE;
            }
            i += 2 + len;
        }
        return MT_NONE;
    }
    /* SVG: text; skip BOM/whitespace/XML declaration/comments, root element must be <svg */
    size_t i = 0;
    if (n >= 3 && d[0] == 0xef && d[1] == 0xbb && d[2] == 0xbf) i = 3;
    for (size_t k = i; k < n; k++) if (!d[k]) return MT_NONE;
    for (;;) {
        while (i < n && c_space(d[i])) i++;
        if (i + 4 < n && !memcmp(d + i, "<?xml", 5)) { const char *e = memchr(d + i, '>', n - i); if (!e) return MT_NONE; i = (size_t)((const unsigned char *)e - d) + 1; continue; }
        if (i + 3 < n && !memcmp(d + i, "<!--", 4)) {
            size_t k = i + 4; while (k + 2 < n && memcmp(d + k, "-->", 3)) k++;
            if (k + 2 >= n) return MT_NONE; i = k + 3; continue;
        }
        break;
    }
    if (i + 4 < n && !memcmp(d + i, "<svg", 4) && (c_space(d[i + 4]) || d[i + 4] == '>')) return MT_SVG;
    return MT_NONE;
}

static const char *ci_find(const char *s, size_t n, const char *needle) {
    size_t m = strlen(needle);
    for (size_t i = 0; i + m <= n; i++) if (!strncasecmp(s + i, needle, m)) return s + i;
    return NULL;
}

int media_svg_safe(const char *s, size_t n) {
    static const char *const bad[] = { "<script", "javascript:", "<foreignobject", "<!entity", "<!doctype", "<iframe",
                                       "<embed", "<object", "data:text/html", "@import", NULL };
    for (int i = 0; bad[i]; i++) if (ci_find(s, n, bad[i])) return 0;
    /* event handler attributes: whitespace + on[a-z]+ = */
    for (size_t i = 1; i + 3 < n; i++) {
        if (!c_space((unsigned char)s[i - 1]) || c_lower((unsigned char)s[i]) != 'o' || c_lower((unsigned char)s[i + 1]) != 'n') continue;
        size_t k = i + 2;
        while (k < n && c_alpha((unsigned char)s[k])) k++;
        while (k < n && c_space((unsigned char)s[k])) k++;
        if (k > i + 2 && k < n && s[k] == '=') return 0;
    }
    /* external references: href / xlink:href / url( must be local (#...) */
    for (const char *p = s; (p = ci_find(p, n - (size_t)(p - s), "href")); p += 4) {
        const char *q = p + 4;
        while (q < s + n && (c_space((unsigned char)*q) || *q == '=')) q++;
        if (q < s + n && (*q == '"' || *q == '\'')) q++;
        if (q < s + n && *q != '#') return 0;
    }
    for (const char *p = s; (p = ci_find(p, n - (size_t)(p - s), "url(")); p += 4) {
        const char *q = p + 4;
        while (q < s + n && (c_space((unsigned char)*q) || *q == '"' || *q == '\'')) q++;
        if (q < s + n && *q != '#') return 0;
    }
    return 1;
}

int media_name_ok(const char *name, char prefix) {
    if (name[0] != prefix) return 0;
    size_t k = 1;
    while (name[k] >= '0' && name[k] <= '9') k++;
    if (k == 1 || k > 7) return 0;
    const char *e = name + k;
    if (prefix == 'u') return !strcmp(e, ".png") || !strcmp(e, ".svg");
    return !strcmp(e, ".jpg") || !strcmp(e, ".png");
}

static int builtin_name_ok(const char *n) {
    size_t k = strspn(n, "abcdefghijklmnopqrstuvwxyz0123456789-");
    return k > 0 && k <= 40;
}

/* ---- files ---- */
static void sub_path(char *out, size_t cap, const char *sub, const char *name) {
    snprintf(out, cap, "%s/%s%s%s", g_dir, sub, name ? "/" : "", name ? name : "");
}

static int write_atomic(const char *path, const void *d, size_t n) {
    char tmp[300]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    const char *p = d; size_t left = n;
    while (left) { ssize_t w = write(fd, p, left); if (w < 0) { if (errno == EINTR) continue; close(fd); unlink(tmp); return -1; } p += w; left -= (size_t)w; }
    if (fsync(fd) || close(fd)) { unlink(tmp); return -1; }
    if (rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

/* names in <data>/<sub> accepted by media_name_ok(prefix); returns count, fills up to max */
static int list_dir(const char *sub, char prefix, char (*names)[24], int max, int *maxnum) {
    char p[256]; sub_path(p, sizeof p, sub, NULL);
    DIR *d = opendir(p);
    int n = 0;
    if (maxnum) *maxnum = 0;
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (strlen(e->d_name) >= 24 || !media_name_ok(e->d_name, prefix)) continue;
        int num = atoi(e->d_name + 1);
        if (maxnum && num > *maxnum) *maxnum = num;
        if (n < max) snprintf(names[n], 24, "%s", e->d_name);
        n++;
    }
    closedir(d);
    /* stable order: by number */
    for (int i = 1; i < n && i < max; i++)
        for (int k = i; k > 0 && atoi(names[k] + 1) < atoi(names[k - 1] + 1); k--) {
            char t[24]; memcpy(t, names[k], 24); memcpy(names[k], names[k - 1], 24); memcpy(names[k - 1], t, 24);
        }
    return n;
}

void media_init(const char *data_dir) {
    snprintf(g_dir, sizeof g_dir, "%s", data_dir);
    static const char *const subs[] = { "icons", "backgrounds" };
    char p[256];
    for (int i = 0; i < 2; i++) { sub_path(p, sizeof p, subs[i], NULL); mkdir(p, 0755); }
    /* <data>/bg/ (photos written by M4 builds) is left alone: the owner may delete it, nothing reads it now */
}

void media_state_json(jbuf_t *j) {
    char names[MEDIA_MAX_ICONS][24];
    jb_obj_begin(j);
    jb_key(j, "patterns"); jb_arr_begin(j);
    for (unsigned i = 0; i < g_media_nbuiltin; i++) {
        const media_builtin_t *b = &g_media_builtin[i];
        jb_val_comma(j); jb_obj_begin(j);
        jb_kv_str(j, "name", b->name); jb_printf(j, ",\"url\":\"/bg/p/%s.svg\"", b->name);
        jb_kv_int(j, "w", b->w); jb_kv_int(j, "h", b->h);
        jb_obj_end(j);
    }
    jb_arr_end(j);
    pthread_mutex_lock(&g_mu);
    int n = list_dir("backgrounds", 'b', names, MEDIA_MAX_ICONS, NULL);
    jb_key(j, "backgrounds"); jb_arr_begin(j);
    for (int i = 0; i < n && i < MEDIA_MAX_ICONS; i++) { jb_val_comma(j); jb_obj_begin(j); jb_kv_str(j, "name", names[i]); jb_printf(j, ",\"url\":\"/bg/u/%s\"", names[i]); jb_obj_end(j); }
    jb_arr_end(j);
    n = list_dir("icons", 'u', names, MEDIA_MAX_ICONS, NULL);
    jb_key(j, "icons"); jb_arr_begin(j);
    for (int i = 0; i < n && i < MEDIA_MAX_ICONS; i++) { jb_val_comma(j); jb_obj_begin(j); jb_kv_str(j, "name", names[i]); jb_printf(j, ",\"url\":\"/icon/%s\"", names[i]); jb_obj_end(j); }
    jb_arr_end(j);
    pthread_mutex_unlock(&g_mu);
    jb_key(j, "limits"); jb_obj_begin(j);
    jb_kv_int(j, "icon_bytes", MEDIA_ICON_MAX); jb_kv_int(j, "background_bytes", MEDIA_BG_MAX);
    jb_kv_int(j, "icons", MEDIA_MAX_ICONS); jb_kv_int(j, "backgrounds", MEDIA_MAX_BGS);
    jb_obj_end(j);
    jb_obj_end(j);
}

/* ---- handlers ---- */
static void media_changed(void) { registry_bump(); sse_publish("media", "{}"); }

/* validation + atomic store; 0 ok, else HTTP status (code/detail filled) */
static int store(const unsigned char *d, size_t n, int icon, char *name, size_t cap, const char **code, const char **detail) {
    static char dimmsg[48];
    size_t lim = icon ? MEDIA_ICON_MAX : MEDIA_BG_MAX;
    *detail = NULL;
    if (!n) { *code = "empty_body"; *detail = "send the file as the request body"; return 400; }
    if (n > lim) { *code = "too_large"; return 413; }
    int w, h, t = media_sniff(d, n, &w, &h);
    int ok_type = icon ? (t == MT_PNG || t == MT_SVG) : (t == MT_PNG || t == MT_JPEG);
    if (!ok_type) { *code = "unsupported_type"; *detail = icon ? "PNG or SVG" : "JPEG or PNG"; return 415; }
    int dim = icon ? MEDIA_ICON_DIM : MEDIA_BG_DIM;
    if (w > dim || h > dim) { snprintf(dimmsg, sizeof dimmsg, "max %dx%d", dim, dim); *code = "too_big_dimensions"; *detail = dimmsg; return 422; }
    if (t == MT_SVG && !media_svg_safe((const char *)d, n)) { *code = "unsafe_svg"; *detail = "scripts, event handlers and external references are not allowed"; return 422; }
    const char *sub = icon ? "icons" : "backgrounds";
    char names[MEDIA_MAX_ICONS][24], p[256];
    pthread_mutex_lock(&g_mu);
    int maxnum = 0, cnt = list_dir(sub, icon ? 'u' : 'b', names, MEDIA_MAX_ICONS, &maxnum);
    if (cnt >= (icon ? MEDIA_MAX_ICONS : MEDIA_MAX_BGS)) {
        pthread_mutex_unlock(&g_mu);
        *code = icon ? "too_many_icons" : "too_many_backgrounds"; return 409;
    }
    snprintf(name, cap, "%c%d.%s", icon ? 'u' : 'b', maxnum + 1, t == MT_PNG ? "png" : t == MT_SVG ? "svg" : "jpg");
    sub_path(p, sizeof p, sub, name);
    int rc = write_atomic(p, d, n);
    pthread_mutex_unlock(&g_mu);
    if (rc) { lg("media: write %s failed (errno %d)", p, errno); *code = "save_failed"; return 500; }
    lg("media: stored %s (%zu bytes, %dx%d)", p, n, w, h);
    return 0;
}

int media_store_bg(const unsigned char *d, size_t n, char *name, size_t cap, const char **code, const char **detail) {
    return store(d, n, 0, name, cap, code, detail);
}

int media_store_icon(const unsigned char *d, size_t n, char *name, size_t cap, const char **code, const char **detail) {
    return store(d, n, 1, name, cap, code, detail);
}

void media_icon_stored(http_conn_t *c, const char *name) {
    char out[200];
    snprintf(out, sizeof out, "{\"ok\":true,\"name\":\"%s\",\"url\":\"/icon/%s\",\"icon\":\"upload:%s\"}", name, name, name);
    http_send_json(c->fd, 201, out);
    media_changed();
}

void media_bg_stored(http_conn_t *c, const char *name) {
    char out[200];
    snprintf(out, sizeof out, "{\"ok\":true,\"name\":\"%s\",\"url\":\"/bg/u/%s\",\"background\":{\"kind\":\"upload\",\"value\":\"%s\"}}", name, name, name);
    http_send_json(c->fd, 201, out);
    media_changed();
}

static void upload(http_conn_t *c, const http_req_t *r, int icon) {
    char name[24]; const char *code, *detail;
    int st = store((const unsigned char *)r->body, r->body_len, icon, name, sizeof name, &code, &detail);
    if (st) { if (detail) http_send_error_detail(c->fd, st, code, detail); else http_send_error(c->fd, st, code); return; }
    if (!icon) media_bg_stored(c, name); else media_icon_stored(c, name);
}
void media_h_icon_upload(http_conn_t *c, const http_req_t *r) { upload(c, r, 1); }
void media_h_bg_upload(http_conn_t *c, const http_req_t *r) { upload(c, r, 0); }

static void remove_item(http_conn_t *c, const http_req_t *r, const char *prefix_path, const char *sub, char prefix) {
    char name[64] = "", p[256];
    const char *raw = r->path + strlen(prefix_path);
    if (http_url_decode(raw, strlen(raw), name, sizeof name) <= 0 || !media_name_ok(name, prefix)) {
        http_send_error(c->fd, 400, "bad_name"); return;
    }
    sub_path(p, sizeof p, sub, name);
    pthread_mutex_lock(&g_mu);
    int rc = unlink(p);
    pthread_mutex_unlock(&g_mu);
    if (rc) { http_send_error(c->fd, 404, "not_found"); return; }
    lg("media: removed %s", p);
    if (prefix == 'b') api_background_removed(name);
    http_send_json(c->fd, 200, "{\"ok\":true}");
    media_changed();
}
void media_h_icon_delete(http_conn_t *c, const http_req_t *r) { remove_item(c, r, "/api/v1/icons/", "icons", 'u'); }
void media_h_bg_delete(http_conn_t *c, const http_req_t *r) { remove_item(c, r, "/api/v1/backgrounds/", "backgrounds", 'b'); }

static const char *ctype_of(const char *name) {
    const char *e = strrchr(name, '.');
    if (!e) return "application/octet-stream";
    return !strcmp(e, ".png") ? "image/png" : !strcmp(e, ".svg") ? "image/svg+xml" : "image/jpeg";
}
#define SVG_HDRS "X-Content-Type-Options: nosniff\r\nContent-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; sandbox\r\n"

static int send_file(http_conn_t *c, const http_req_t *r, const char *path, const char *name, int immutable) {
    struct stat st;
    if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size > MEDIA_BG_MAX) return -1;
    char etag[64], extra[300];
    snprintf(etag, sizeof etag, "\"f%lld-%lld\"", (long long)st.st_size, (long long)st.st_mtime);
    const char *ct = ctype_of(name);
    snprintf(extra, sizeof extra, "ETag: %s\r\n%s", etag, !strcmp(ct, "image/svg+xml") ? SVG_HDRS : "X-Content-Type-Options: nosniff\r\n");
    if (r->inm[0] && !strcmp(r->inm, etag)) { http_send(c->fd, 304, NULL, extra, NULL, 0); return 0; }
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char *buf = malloc((size_t)st.st_size + 1);
    size_t got = buf ? fread(buf, 1, (size_t)st.st_size, f) : 0;
    fclose(f);
    if (!buf || got != (size_t)st.st_size) { free(buf); return -1; }
    http_send_cached(c->fd, 200, ct, extra, buf, got, immutable);
    free(buf);
    return 0;
}

void media_send_cached(http_conn_t *c, const http_req_t *r, const char *dir, const char *name) {
    const char *dot = strrchr(name, '.');
    size_t n = dot ? (size_t)(dot - name) : 0;
    int ok = dir && dir[0] && n > 0 && n < 72 && strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == n &&
             (!strcmp(dot, ".png") || !strcmp(dot, ".jpg") || !strcmp(dot, ".svg"));
    char p[320];
    if (ok) { snprintf(p, sizeof p, "%s/%s", dir, name); ok = !send_file(c, r, p, name, 1); }   /* name = content key */
    if (!ok) http_send_error(c->fd, 404, "not_found");
}

void media_h_get(http_conn_t *c, const http_req_t *r) {
    char name[64] = "", p[256];
    const char *path = r->path;
    int ok = -1;
    if (!strncmp(path, "/icon/", 6)) {
        snprintf(name, sizeof name, "%s", path + 6);
        if (media_name_ok(name, 'u')) { sub_path(p, sizeof p, "icons", name); ok = send_file(c, r, p, name, 0); }
    } else if (!strncmp(path, "/bg/u/", 6)) {
        snprintf(name, sizeof name, "%s", path + 6);
        if (media_name_ok(name, 'b')) { sub_path(p, sizeof p, "backgrounds", name); ok = send_file(c, r, p, name, 0); }
    } else if (!strncmp(path, "/bg/p/", 6)) {
        snprintf(name, sizeof name, "%s", path + 6);
        char *dot = strrchr(name, '.');
        if (dot && !strcmp(dot, ".svg")) {
            *dot = 0;
            for (unsigned i = 0; builtin_name_ok(name) && ok < 0 && i < g_media_nbuiltin; i++) {
                const media_builtin_t *b = &g_media_builtin[i];
                if (strcmp(b->name, name)) continue;
                char extra[240];
                snprintf(extra, sizeof extra, "ETag: %s\r\n%s", b->etag, SVG_HDRS);
                if (r->inm[0] && !strcmp(r->inm, b->etag)) http_send(c->fd, 304, NULL, extra, NULL, 0);
                else http_send_cached(c->fd, 200, b->ctype, extra, b->data, b->len, 0);
                ok = 0;
            }
        }
    }
    if (ok < 0) http_send_error(c->fd, 404, "not_found");
}
