/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "static.h"
#include "log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char g_dev[200];

void static_set_dev_dir(const char *dir) {
    struct stat st;
    g_dev[0] = 0;
    if (dir && dir[0] && !stat(dir, &st) && S_ISDIR(st.st_mode)) {
        snprintf(g_dev, sizeof g_dev, "%s", dir);
        lg("static: dev mode, files from %s override the embedded UI", g_dev);
    }
}
int static_dev_active(void) { return g_dev[0] != 0; }

const asset_t *static_find(const char *path) {
    for (unsigned i = 0; i < g_nassets; i++) if (!strcmp(g_assets[i].path, path)) return &g_assets[i];
    return NULL;
}

static const char *ctype_of(const char *p) {
    const char *dot = strrchr(p, '.');
    if (!dot) return "application/octet-stream";
    if (!strcmp(dot, ".html")) return "text/html; charset=utf-8";
    if (!strcmp(dot, ".js")) return "application/javascript; charset=utf-8";
    if (!strcmp(dot, ".css")) return "text/css; charset=utf-8";
    if (!strcmp(dot, ".json")) return "application/json; charset=utf-8";
    if (!strcmp(dot, ".svg")) return "image/svg+xml";
    if (!strcmp(dot, ".png")) return "image/png";
    if (!strcmp(dot, ".jpg") || !strcmp(dot, ".jpeg")) return "image/jpeg";
    if (!strcmp(dot, ".ico")) return "image/x-icon";
    return "application/octet-stream";
}

static int safe_path(const char *p) {
    if (p[0] != '/' || strstr(p, "..") || strstr(p, "//") || strchr(p, '\\')) return 0;
    for (const unsigned char *c = (const unsigned char *)p; *c; c++) if (*c < 0x21 || *c == '%') return 0;
    return 1;
}

static int serve_dev(int fd, const char *path) {
    char full[512];
    snprintf(full, sizeof full, "%s%s", g_dev, path);
    struct stat st;
    if (stat(full, &st) || !S_ISREG(st.st_mode) || st.st_size > 8 * 1024 * 1024) return -1;
    FILE *f = fopen(full, "rb");
    if (!f) return -1;
    char *b = malloc((size_t)st.st_size + 1);
    size_t n = b ? fread(b, 1, (size_t)st.st_size, f) : 0;
    fclose(f);
    if (!b) { http_send_error(fd, 503, "oom"); return 0; }
    http_send(fd, 200, ctype_of(path), "X-PS5Dash-Dev: 1\r\n", b, n);
    free(b);
    return 0;
}

int static_serve(int fd, const http_req_t *r, const char *path) {
    if (!strcmp(path, "/")) path = "/index.html";
    if (!safe_path(path)) return -1;
    if (g_dev[0] && !serve_dev(fd, path)) return 0;
    const asset_t *a = static_find(path);
    if (!a) return -1;
    char extra[256];
    int head = !strcmp(r->method, "HEAD");
    snprintf(extra, sizeof extra, "ETag: %s\r\nVary: Accept-Encoding\r\n", a->etag);
    if (r->inm[0] && strstr(r->inm, a->etag)) {
        http_send(fd, 304, NULL, extra, NULL, 0);
        return 0;
    }
    int gz = r->gzip_ok && a->gz;
    char ex2[320];
    snprintf(ex2, sizeof ex2, "%s%s", extra, gz ? "Content-Encoding: gzip\r\n" : "");
    const void *body = gz ? (const void *)a->gz : (const void *)a->data;
    size_t len = gz ? a->gzlen : a->len;
    if (head) {   /* headers with the real length, no body */
        char h[640];
        int n = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: %s\r\nConnection: close\r\n%s\r\n",
                         a->ctype, len, a->immutable ? "public, max-age=31536000, immutable" : "no-cache", ex2);
        if (n > 0 && (size_t)n < sizeof h) http_write_all(fd, h, (size_t)n);
        return 0;
    }
    http_send_cached(fd, 200, a->ctype, ex2, body, len, a->immutable);
    return 0;
}
