/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Static files: web/dist embedded into the ELF by tools/embed_web.py (raw + gzip + ETag). HTML is served no-cache,
   hashed assets (app-<hash>.js) with a one-year immutable cache. Dev mode: if <data>/www/<file> exists it wins
   (no rebuild of the ELF to try a UI change on the console). */
#ifndef PS5DASH_STATIC_H
#define PS5DASH_STATIC_H
#include "http.h"

typedef struct {
    const char *path;                /* "/index.html", "/assets/app-1a2b3c4d.js" */
    const char *ctype;
    const unsigned char *data; unsigned len;
    const unsigned char *gz; unsigned gzlen;
    const char *etag;                /* quoted */
    int immutable;
} asset_t;

extern const asset_t g_assets[];
extern const unsigned g_nassets;

/* dev directory (NULL/"" = off); only used if it exists */
void static_set_dev_dir(const char *dir);
int static_dev_active(void);
/* serves path ("/" -> /index.html); returns 0 if handled (response sent), -1 if not found */
int static_serve(int fd, const http_req_t *r, const char *path);
const asset_t *static_find(const char *path);
#endif
