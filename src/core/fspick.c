/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fspick.h"
#include "json.h"
#include "jsonp.h"
#include "log.h"
#include "media.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_roots[FSPICK_MAX_ROOTS][96];
static int g_nroots;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

void fspick_set_roots(const char *const *roots, int n) {
    pthread_mutex_lock(&g_mu);
    g_nroots = 0;
    for (int i = 0; i < n && g_nroots < FSPICK_MAX_ROOTS; i++) {
        size_t l = strlen(roots[i]);
        if (l < 2 || l >= sizeof g_roots[0] || roots[i][0] != '/') continue;
        snprintf(g_roots[g_nroots], sizeof g_roots[0], "%s", roots[i]);
        if (g_roots[g_nroots][l - 1] == '/') g_roots[g_nroots][l - 1] = 0;
        g_nroots++;
    }
    pthread_mutex_unlock(&g_mu);
}

void fspick_init(void) {
    const char *env = getenv("PS5DASH_FS_ROOTS");     /* host tests only; unset on the console */
    const char *list[FSPICK_MAX_ROOTS];
    static char buf[1024];
    int n = 0;
    if (env && *env) {
        snprintf(buf, sizeof buf, "%s", env);
        for (char *p = buf; p && *p && n < FSPICK_MAX_ROOTS; ) {
            char *e = strchr(p, ':');
            if (e) *e++ = 0;
            list[n++] = p; p = e;
        }
    } else {
        static char names[16][16];
        list[n++] = "/data";
        for (int i = 0; i < 8; i++) { snprintf(names[i], sizeof names[i], "/mnt/usb%d", i); list[n++] = names[i]; }
        for (int i = 0; i < 8; i++) { snprintf(names[8 + i], sizeof names[0], "/mnt/ext%d", i); list[n++] = names[8 + i]; }
    }
    fspick_set_roots(list, n);
}

int fspick_is_picture(const char *name) {
    const char *e = strrchr(name, '.');
    if (!e || e == name) return 0;
    char x[6]; size_t k = 0;
    for (e++; *e && k < sizeof x - 1; e++) x[k++] = (char)lower((unsigned char)*e);
    if (*e) return 0;
    x[k] = 0;
    return !strcmp(x, "jpg") || !strcmp(x, "jpeg") || !strcmp(x, "png");
}

static int is_json(const char *name) {
    size_t n = strlen(name);
    return n > 5 && (!strcmp(name + n - 5, ".json") || !strcmp(name + n - 5, ".JSON"));
}

int fspick_name_ok(const char *name, const char *ext) {
    size_t n = strlen(name), el = strlen(ext);
    if (n <= el || n > 64 || name[0] == '.' || strcmp(name + n - el, ext)) return 0;
    return strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == n && !strstr(name, "..");
}

/* index of the root that contains p (p == root or root + "/..."), -1 if none */
static int root_of(const char *p) {
    int best = -1; size_t bl = 0;
    for (int i = 0; i < g_nroots; i++) {
        size_t l = strlen(g_roots[i]);
        if (!strncmp(p, g_roots[i], l) && (p[l] == 0 || p[l] == '/') && l > bl) { best = i; bl = l; }
    }
    return best;
}

int fspick_check(const char *path, char *norm, size_t cap) {
    size_t n = strlen(path);
    if (!n || n >= FSPICK_PATH_MAX || n >= cap || path[0] != '/') return FSP_BADPATH;
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)path[i];
        if (ch < 0x20 || ch == 0x7f || ch == '\\') return FSP_BADPATH;
        if (ch == '/' && path[i + 1] == '/') return FSP_BADPATH;
    }
    /* components: no "." / ".." */
    for (const char *p = path; *p; ) {
        p++;
        const char *e = strchr(p, '/'); size_t l = e ? (size_t)(e - p) : strlen(p);
        if ((l == 1 && p[0] == '.') || (l == 2 && p[0] == '.' && p[1] == '.')) return FSP_BADPATH;
        if (!e) break;
        p = e;
    }
    memcpy(norm, path, n + 1);
    if (n > 1 && norm[n - 1] == '/') norm[n - 1] = 0;
    pthread_mutex_lock(&g_mu);
    int r = root_of(norm);
    pthread_mutex_unlock(&g_mu);
    return r < 0 ? FSP_OUTSIDE : FSP_OK;
}

int fspick_resolve(const char *path, char *real, size_t cap) {
    char norm[FSPICK_PATH_MAX], rp[PATH_MAX], rr[PATH_MAX], root[96];
    int rc = fspick_check(path, norm, sizeof norm);
    if (rc) return rc;
    pthread_mutex_lock(&g_mu);
    int ri = root_of(norm);
    snprintf(root, sizeof root, "%s", ri >= 0 ? g_roots[ri] : "");
    pthread_mutex_unlock(&g_mu);
    if (!root[0]) return FSP_OUTSIDE;
    if (!realpath(root, rr) || !realpath(norm, rp)) return FSP_MISSING;
    size_t l = strlen(rr);
    if (strncmp(rp, rr, l) || (rp[l] && rp[l] != '/' && !(l == 1 && rr[0] == '/'))) return FSP_OUTSIDE;
    if (strlen(rp) >= cap) return FSP_BADPATH;
    snprintf(real, cap, "%s", rp);
    return FSP_OK;
}

static void send_fsp_error(http_conn_t *c, int rc) {
    if (rc == FSP_OUTSIDE) http_send_error_detail(c->fd, 403, "outside", "only /data, /mnt/usbN and /mnt/extN");
    else if (rc == FSP_MISSING) http_send_error(c->fd, 404, "not_found");
    else if (rc == FSP_BADTYPE) http_send_error_detail(c->fd, 415, "unsupported_type", "JPEG or PNG");
    else http_send_error(c->fd, 400, "bad_path");
}

typedef struct { char name[256]; int dir; long long size; } fsent_t;

static int ent_cmp(const void *a, const void *b) {
    const fsent_t *x = a, *y = b;
    if (x->dir != y->dir) return y->dir - x->dir;
    for (const unsigned char *p = (const unsigned char *)x->name, *q = (const unsigned char *)y->name; ; p++, q++) {
        int d = lower(*p) - lower(*q);
        if (d || !*p) return d;
    }
}

static void list_roots(http_conn_t *c) {
    jbuf_t j; jb_init(&j);
    jb_obj_begin(&j); jb_key(&j, "roots"); jb_arr_begin(&j);
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < g_nroots; i++) {
        struct stat st;
        if (stat(g_roots[i], &st) || !S_ISDIR(st.st_mode)) continue;
        jb_val_comma(&j); jb_obj_begin(&j); jb_kv_str(&j, "path", g_roots[i]); jb_obj_end(&j);
    }
    pthread_mutex_unlock(&g_mu);
    jb_arr_end(&j); jb_obj_end(&j);
    if (j.oom) http_send_error(c->fd, 500, "oom"); else http_send_json(c->fd, 200, j.buf);
    jb_free(&j);
}

void fspick_h_list(http_conn_t *c, const http_req_t *r) {
    char path[FSPICK_PATH_MAX + 1], norm[FSPICK_PATH_MAX], real[PATH_MAX];
    if (http_query_get(r->query, "path", path, sizeof path) <= 0) { list_roots(c); return; }
    char kind[12] = "picture";
    http_query_get(r->query, "kind", kind, sizeof kind);       /* picture (default) | json */
    int want_json = !strcmp(kind, "json");
    int rc = fspick_check(path, norm, sizeof norm);
    if (!rc) rc = fspick_resolve(norm, real, sizeof real);
    if (rc) { send_fsp_error(c, rc); return; }
    DIR *d = opendir(real);
    if (!d) { send_fsp_error(c, FSP_MISSING); return; }
    fsent_t *ents = calloc(FSPICK_MAX_ENTRIES, sizeof *ents);
    if (!ents) { closedir(d); http_send_error(c->fd, 500, "oom"); return; }
    int n = 0, truncated = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof ents[0].name) continue;
        char full[PATH_MAX + 260], sub[PATH_MAX];
        snprintf(full, sizeof full, "%s/%s", strcmp(norm, "/") ? norm : "", e->d_name);
        struct stat st;
        if (fspick_resolve(full, sub, sizeof sub) || stat(sub, &st)) continue;   /* outside via symlink, gone, too long */
        int dir = S_ISDIR(st.st_mode);
        if (!dir && !(S_ISREG(st.st_mode) && st.st_size > 0 && (want_json ? is_json(e->d_name) : fspick_is_picture(e->d_name)))) continue;
        if (n >= FSPICK_MAX_ENTRIES) { truncated = 1; break; }
        snprintf(ents[n].name, sizeof ents[n].name, "%s", e->d_name);
        ents[n].dir = dir; ents[n].size = dir ? 0 : (long long)st.st_size;
        n++;
    }
    closedir(d);
    qsort(ents, (size_t)n, sizeof *ents, ent_cmp);
    jbuf_t j; jb_init(&j);
    jb_obj_begin(&j);
    jb_kv_str(&j, "path", norm);
    /* parent: "" at a root (the UI goes back to the root list) */
    char parent[FSPICK_PATH_MAX]; snprintf(parent, sizeof parent, "%s", norm);
    pthread_mutex_lock(&g_mu);
    int at_root = 0;
    for (int i = 0; i < g_nroots; i++) if (!strcmp(g_roots[i], norm)) at_root = 1;
    pthread_mutex_unlock(&g_mu);
    char *slash = strrchr(parent, '/');
    if (at_root || !slash) parent[0] = 0; else if (slash == parent) parent[1] = 0; else *slash = 0;
    jb_kv_str(&j, "parent", parent);
    jb_key(&j, "entries"); jb_arr_begin(&j);
    for (int i = 0; i < n; i++) {
        jb_val_comma(&j); jb_obj_begin(&j); jb_kv_str(&j, "name", ents[i].name);
        if (ents[i].dir) jb_kv_bool(&j, "dir", 1); else jb_printf(&j, ",\"size\":%lld", ents[i].size);
        jb_obj_end(&j);
    }
    jb_arr_end(&j);
    jb_kv_bool(&j, "truncated", truncated);
    jb_obj_end(&j);
    free(ents);
    if (j.oom) http_send_error(c->fd, 500, "oom"); else http_send_json(c->fd, 200, j.buf);
    jb_free(&j);
}

/* resolve + open a picture: 0 and *buf (malloc) / *len, else FSP_* or -413 */
static int read_picture(const char *path, unsigned char **buf, size_t *len) {
    char real[PATH_MAX];
    const char *base = strrchr(path, '/');
    if (!base || !fspick_is_picture(base + 1)) return path[0] == '/' ? FSP_BADTYPE : FSP_BADPATH;
    int rc = fspick_resolve(path, real, sizeof real);
    if (rc) return rc;
    int fd = open(real, O_RDONLY);
    if (fd < 0) return FSP_MISSING;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) { close(fd); return FSP_BADTYPE; }
    if (st.st_size <= 0) { close(fd); return FSP_BADTYPE; }
    if (st.st_size > MEDIA_BG_MAX) { close(fd); return -413; }
    unsigned char *b = malloc((size_t)st.st_size);
    size_t got = 0;
    while (b && got < (size_t)st.st_size) {
        ssize_t k = read(fd, b + got, (size_t)st.st_size - got);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        got += (size_t)k;
    }
    close(fd);
    if (!b || got != (size_t)st.st_size) { free(b); return FSP_MISSING; }
    *buf = b; *len = got;
    return 0;
}

int fspick_read_json(const char *path, size_t max, char **buf, size_t *len) {
    char real[PATH_MAX];
    const char *base = strrchr(path, '/');
    if (!base || !is_json(base + 1)) return path[0] == '/' ? FSP_BADTYPE : FSP_BADPATH;
    int rc = fspick_resolve(path, real, sizeof real);
    if (rc) return rc;
    int fd = open(real, O_RDONLY);
    if (fd < 0) return FSP_MISSING;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) { close(fd); return FSP_BADTYPE; }
    if ((size_t)st.st_size > max) { close(fd); return -413; }
    char *b = malloc((size_t)st.st_size + 1);
    size_t got = 0;
    while (b && got < (size_t)st.st_size) {
        ssize_t k = read(fd, b + got, (size_t)st.st_size - got);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        got += (size_t)k;
    }
    close(fd);
    if (!b || got != (size_t)st.st_size) { free(b); return FSP_MISSING; }
    b[got] = 0; *buf = b; *len = got;
    return 0;
}

int fspick_write(const char *dir, const char *name, const void *d, size_t n, char *out, size_t cap) {
    char norm[FSPICK_PATH_MAX], real[PATH_MAX], tmp[PATH_MAX + 80], dst[PATH_MAX + 80];
    if (!fspick_name_ok(name, ".json")) return FSP_BADPATH;
    int rc = fspick_check(dir, norm, sizeof norm);
    if (!rc) rc = fspick_resolve(norm, real, sizeof real);
    if (rc) return rc;
    struct stat st;
    if (stat(real, &st) || !S_ISDIR(st.st_mode)) return FSP_MISSING;
    snprintf(dst, sizeof dst, "%s/%s", real, name);
    if (!lstat(dst, &st) && !S_ISREG(st.st_mode)) return FSP_BADTYPE;     /* never through a symlink / onto a dir */
    snprintf(tmp, sizeof tmp, "%s/.%s.tmp", real, name);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644);
    if (fd < 0) return FSP_MISSING;
    size_t off = 0;
    while (off < n) {
        ssize_t k = write(fd, (const char *)d + off, n - off);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        off += (size_t)k;
    }
    int ok = off == n && !fsync(fd);
    if (close(fd)) ok = 0;
    if (!ok || rename(tmp, dst)) { unlink(tmp); return FSP_MISSING; }
    snprintf(out, cap, "%s/%s", strcmp(norm, "/") ? norm : "", name);
    return 0;
}

void fspick_send_error(http_conn_t *c, int rc) { if (rc == -413) http_send_error(c->fd, 413, "too_large"); else send_fsp_error(c, rc); }

void fspick_h_file(http_conn_t *c, const http_req_t *r) {
    char path[FSPICK_PATH_MAX + 1];
    unsigned char *b = NULL; size_t n = 0;
    if (http_query_get(r->query, "path", path, sizeof path) <= 0) { send_fsp_error(c, FSP_BADPATH); return; }
    int rc = read_picture(path, &b, &n);
    if (rc == -413) { http_send_error(c->fd, 413, "too_large"); return; }
    if (rc) { send_fsp_error(c, rc); return; }
    int w, h, t = media_sniff(b, n, &w, &h);
    if (t != MT_JPEG && t != MT_PNG) { free(b); send_fsp_error(c, FSP_BADTYPE); return; }
    http_send(c->fd, 200, t == MT_PNG ? "image/png" : "image/jpeg", "X-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\n", b, n);
    free(b);
}

static void do_import(http_conn_t *c, const http_req_t *r, int icon) {
    char err[96];
    jnode_t *root = jp_parse(r->body ? r->body : "", r->body_len, err, sizeof err);
    const char *path = root ? jp_str(root, "path", NULL) : NULL;
    if (!path || !*path) { jp_free(root); http_send_error_detail(c->fd, 400, "bad_request", "expected {\"path\":\"...\"}"); return; }
    unsigned char *b = NULL; size_t n = 0;
    int rc = read_picture(path, &b, &n);
    if (rc == -413) { jp_free(root); http_send_error(c->fd, 413, "too_large"); return; }
    if (rc) { jp_free(root); send_fsp_error(c, rc); return; }
    char name[24]; const char *code, *detail;
    int st = icon ? media_store_icon(b, n, name, sizeof name, &code, &detail) : media_store_bg(b, n, name, sizeof name, &code, &detail);
    free(b);
    if (!st) lg("fspick: imported %s as %s", path, name);
    jp_free(root);
    if (st) { if (detail) http_send_error_detail(c->fd, st, code, detail); else http_send_error(c->fd, st, code); return; }
    if (icon) media_icon_stored(c, name); else media_bg_stored(c, name);
}
void fspick_h_import(http_conn_t *c, const http_req_t *r) { do_import(c, r, 0); }
void fspick_h_import_icon(http_conn_t *c, const http_req_t *r) { do_import(c, r, 1); }
