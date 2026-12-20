/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Server-side file picker for background pictures (docs/M4-NOTES.md): the console browser has no working
   <input type=file>, so the UI browses the console's disks through the server and imports a picture by path
   (the approach of Transmission-PS5's ps5_files picker).
     GET  /api/v1/fs                  {roots:[{path}]}                      existing whitelisted roots
     GET  /api/v1/fs?path=/mnt/usb0/x {path,parent,entries:[{name,dir}|{name,size}],truncated}
     GET  /api/v1/fs/file?path=...    the picture itself (preview; JPEG/PNG only, <= MEDIA_BG_MAX)
     POST /api/v1/background/import   {"path":"..."} -> copied to <data>/backgrounds/b<N> (same checks as upload)
   Rules: absolute path below a whitelisted root (/data, /mnt/usbN, /mnt/extN); no "." / ".." components, no
   control characters or backslashes; after realpath() the target must still be below the root's realpath
   (symlinks pointing outside are hidden from listings and refused); hidden names (".x") are not listed; only
   directories and *.jpg|*.jpeg|*.png files are listed; at most FSPICK_MAX_ENTRIES entries. Read-only except the
   copy into <data>/backgrounds. */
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

void fspick_h_list(http_conn_t *c, const http_req_t *r);
void fspick_h_file(http_conn_t *c, const http_req_t *r);
void fspick_h_import(http_conn_t *c, const http_req_t *r);
/* POST /api/v1/icons/import {path}: a PNG from a disk as an own icon (console has no file input) */
void fspick_h_import_icon(http_conn_t *c, const http_req_t *r);
#endif
