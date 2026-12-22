/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Server-side file browser (docs/archive/M4-NOTES.md, ux3): the console browser has no working <input type=file> nor
   downloads, so the UI browses the console's disks through the server for every file it needs (background,
   own icon, config import/export; one picker in web/src/picker.ts).
     GET  /api/v1/fs                  {roots:[{path}]}                      existing whitelisted roots
     GET  /api/v1/fs?path=/mnt/usb0/x[&kind=picture|json] {path,parent,entries:[{name,dir}|{name,size}],truncated}
     POST /api/v1/export/fs           {"dir":"...","name":"x.json"} -> the config written there (api.c)
     POST /api/v1/import/fs           {"path":"...x.json"} -> config replaced from that file (api.c)
     GET  /api/v1/fs/file?path=...    the picture itself (preview; JPEG/PNG only, <= MEDIA_BG_MAX)
     POST /api/v1/background/import   {"path":"..."} -> copied to <data>/backgrounds/b<N> (same checks as upload)
   Rules: absolute path below a whitelisted root (/data, /mnt/usbN, /mnt/extN); no "." / ".." components, no
   control characters or backslashes; after realpath() the target must still be below the root's realpath
   (symlinks pointing outside are hidden from listings and refused); hidden names (".x") are not listed; only
   directories and *.jpg|*.jpeg|*.png (or *.json) files are listed; at most FSPICK_MAX_ENTRIES entries. Writes:
   only the config export, a validated name ([A-Za-z0-9._-], *.json) in an existing whitelisted directory, via a
   temporary file + rename, never through a symlink. */
#ifndef PS5DASH_FSPICK_H
#define PS5DASH_FSPICK_H
#include "http.h"
#include <stddef.h>

#define FSPICK_MAX_ROOTS   24
#define FSPICK_MAX_ENTRIES 400
#define FSPICK_PATH_MAX    400

enum { FSP_OK = 0, FSP_OUTSIDE = 1, FSP_MISSING = 2, FSP_BADPATH = 3, FSP_BADTYPE = 4 };

/* roots: PS5DASH_FS_ROOTS (colon-separated, host tests) or the console defaults */
void fspick_init(void);
void fspick_set_roots(const char *const *roots, int n);
/* lexical check + normalisation (strips a trailing '/'); FSP_OK / FSP_OUTSIDE / FSP_BADPATH */
int fspick_check(const char *path, char *norm, size_t cap);
/* fspick_check + realpath below the same root's realpath; real filled. + FSP_MISSING */
int fspick_resolve(const char *path, char *real, size_t cap);
/* 1 if the name has a picture extension (.jpg/.jpeg/.png, any case) */
int fspick_is_picture(const char *name);

/* export/import file names: [A-Za-z0-9._-]{1,64} ending in ext, no leading dot, no ".." */
int fspick_name_ok(const char *name, const char *ext);
/* read a *.json file (<= max bytes, NUL-terminated malloc'd); 0, FSP_* or -413 */
int fspick_read_json(const char *path, size_t max, char **buf, size_t *len);
/* write <dir>/<name> (atomic); out = the written path. 0 or FSP_* */
int fspick_write(const char *dir, const char *name, const void *d, size_t n, char *out, size_t cap);
void fspick_send_error(http_conn_t *c, int rc);

void fspick_h_list(http_conn_t *c, const http_req_t *r);
void fspick_h_file(http_conn_t *c, const http_req_t *r);
void fspick_h_import(http_conn_t *c, const http_req_t *r);
/* POST /api/v1/icons/import {path}: a PNG from a disk as an own icon (console has no file input) */
void fspick_h_import_icon(http_conn_t *c, const http_req_t *r);
#endif
