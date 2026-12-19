/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Tiny JSON writer: growable buffer, string escaping, comma handling. No parser (not needed in M0). */
#ifndef PS5DASH_JSON_H
#define PS5DASH_JSON_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char *buf;
    size_t len, cap;
    int oom;            /* sticky: allocation failed, output truncated */
    int need_comma;     /* next value inside an object/array gets a leading comma */
} jbuf_t;

void jb_init(jbuf_t *j);
void jb_free(jbuf_t *j);
void jb_raw(jbuf_t *j, const char *s, size_t n);
void jb_puts(jbuf_t *j, const char *s);
void jb_printf(jbuf_t *j, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void jb_str(jbuf_t *j, const char *s);              /* quoted + escaped; NULL -> null */
void jb_obj_begin(jbuf_t *j);
void jb_obj_end(jbuf_t *j);
void jb_arr_begin(jbuf_t *j);
void jb_arr_end(jbuf_t *j);
void jb_key(jbuf_t *j, const char *k);              /* "k": (adds comma if needed) */
void jb_val_comma(jbuf_t *j);                       /* comma before an array element */
void jb_kv_str(jbuf_t *j, const char *k, const char *v);
void jb_kv_int(jbuf_t *j, const char *k, long long v);
void jb_kv_bool(jbuf_t *j, const char *k, int v);
void jb_kv_raw(jbuf_t *j, const char *k, const char *raw); /* raw must be valid JSON; NULL/"" -> null */
int json_valid(const char *s, size_t n);            /* 1 if s is one complete JSON value (strict, depth <= 64) */
#endif
