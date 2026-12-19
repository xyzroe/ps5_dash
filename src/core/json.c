/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "json.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void jb_init(jbuf_t *j) { memset(j, 0, sizeof *j); }
void jb_free(jbuf_t *j) { free(j->buf); memset(j, 0, sizeof *j); }

static int jb_grow(jbuf_t *j, size_t add) {
    if (j->oom) return -1;
    if (j->len + add + 1 <= j->cap) return 0;
    size_t nc = j->cap ? j->cap : 256;
    while (nc < j->len + add + 1) nc *= 2;
    char *nb = realloc(j->buf, nc);
    if (!nb) { j->oom = 1; return -1; }
    j->buf = nb; j->cap = nc;
    return 0;
}

void jb_raw(jbuf_t *j, const char *s, size_t n) {
    if (jb_grow(j, n)) return;
    memcpy(j->buf + j->len, s, n);
    j->len += n; j->buf[j->len] = 0;
}
void jb_puts(jbuf_t *j, const char *s) { jb_raw(j, s, strlen(s)); }

void jb_printf(jbuf_t *j, const char *fmt, ...) {
    char tmp[256];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n < sizeof tmp) { jb_raw(j, tmp, (size_t)n); return; }
    if (jb_grow(j, (size_t)n)) return;
    va_start(ap, fmt);
    vsnprintf(j->buf + j->len, (size_t)n + 1, fmt, ap);
    va_end(ap);
    j->len += (size_t)n;
}

void jb_str(jbuf_t *j, const char *s) {
    if (!s) { jb_puts(j, "null"); return; }
    jb_raw(j, "\"", 1);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        if (c == '"') jb_raw(j, "\\\"", 2);
        else if (c == '\\') jb_raw(j, "\\\\", 2);
        else if (c == '\n') jb_raw(j, "\\n", 2);
        else if (c == '\r') jb_raw(j, "\\r", 2);
        else if (c == '\t') jb_raw(j, "\\t", 2);
        else if (c < 0x20 || c == 0x7f) jb_printf(j, "\\u%04x", c);
        else jb_raw(j, (const char *)&c, 1);
    }
    jb_raw(j, "\"", 1);
}

void jb_val_comma(jbuf_t *j) { if (j->need_comma) jb_raw(j, ",", 1); j->need_comma = 1; }
void jb_obj_begin(jbuf_t *j) { jb_raw(j, "{", 1); j->need_comma = 0; }
void jb_obj_end(jbuf_t *j) { jb_raw(j, "}", 1); j->need_comma = 1; }
void jb_arr_begin(jbuf_t *j) { jb_raw(j, "[", 1); j->need_comma = 0; }
void jb_arr_end(jbuf_t *j) { jb_raw(j, "]", 1); j->need_comma = 1; }
void jb_key(jbuf_t *j, const char *k) { jb_val_comma(j); jb_str(j, k); jb_raw(j, ":", 1); j->need_comma = 0; }
void jb_kv_str(jbuf_t *j, const char *k, const char *v) { jb_key(j, k); jb_str(j, v); j->need_comma = 1; }
void jb_kv_int(jbuf_t *j, const char *k, long long v) { jb_key(j, k); jb_printf(j, "%lld", v); j->need_comma = 1; }
void jb_kv_bool(jbuf_t *j, const char *k, int v) { jb_key(j, k); jb_puts(j, v ? "true" : "false"); j->need_comma = 1; }
void jb_kv_raw(jbuf_t *j, const char *k, const char *raw) {
    jb_key(j, k); jb_puts(j, raw && *raw ? raw : "null"); j->need_comma = 1;
}

/* ---- strict validator (used before embedding client-supplied JSON into the report) ---- */
typedef struct { const char *p, *e; int depth; } jv_t;
static void jv_ws(jv_t *v) { while (v->p < v->e && (*v->p == ' ' || *v->p == '\n' || *v->p == '\r' || *v->p == '\t')) v->p++; }
static int jv_value(jv_t *v);
static int jv_lit(jv_t *v, const char *lit) {
    size_t n = strlen(lit);
    if ((size_t)(v->e - v->p) < n || memcmp(v->p, lit, n)) return 0;
    v->p += n; return 1;
}
static int jv_string(jv_t *v) {
    if (v->p >= v->e || *v->p != '"') return 0;
    v->p++;
    while (v->p < v->e) {
        unsigned char c = (unsigned char)*v->p++;
        if (c == '"') return 1;
        if (c < 0x20) return 0;
        if (c == '\\') {
            if (v->p >= v->e) return 0;
            char x = *v->p++;
            if (x == 'u') {
                for (int i = 0; i < 4; i++, v->p++)
                    if (v->p >= v->e || !strchr("0123456789abcdefABCDEF", *v->p) || !*v->p) return 0;
            } else if (!strchr("\"\\/bfnrt", x) || !x) return 0;
        }
    }
    return 0;
}
static int jv_digits(jv_t *v) { const char *s = v->p; while (v->p < v->e && *v->p >= '0' && *v->p <= '9') v->p++; return v->p > s; }
static int jv_number(jv_t *v) {
    if (v->p < v->e && *v->p == '-') v->p++;
    if (v->p < v->e && *v->p == '0') v->p++;
    else if (!jv_digits(v)) return 0;
    if (v->p < v->e && *v->p == '.') { v->p++; if (!jv_digits(v)) return 0; }
    if (v->p < v->e && (*v->p == 'e' || *v->p == 'E')) {
        v->p++;
        if (v->p < v->e && (*v->p == '+' || *v->p == '-')) v->p++;
        if (!jv_digits(v)) return 0;
    }
    return 1;
}
static int jv_container(jv_t *v, char close, int is_obj) {
    if (++v->depth > 64) return 0;
    v->p++; jv_ws(v);
    if (v->p < v->e && *v->p == close) { v->p++; v->depth--; return 1; }
    for (;;) {
        if (is_obj) {
            jv_ws(v);
            if (!jv_string(v)) return 0;
            jv_ws(v);
            if (v->p >= v->e || *v->p != ':') return 0;
            v->p++;
        }
        if (!jv_value(v)) return 0;
        jv_ws(v);
        if (v->p >= v->e) return 0;
        if (*v->p == ',') { v->p++; continue; }
        if (*v->p == close) { v->p++; v->depth--; return 1; }
        return 0;
    }
}
static int jv_value(jv_t *v) {
    jv_ws(v);
    if (v->p >= v->e) return 0;
    switch (*v->p) {
    case '{': return jv_container(v, '}', 1);
    case '[': return jv_container(v, ']', 0);
    case '"': return jv_string(v);
    case 't': return jv_lit(v, "true");
    case 'f': return jv_lit(v, "false");
    case 'n': return jv_lit(v, "null");
    default: return jv_number(v);
    }
}
int json_valid(const char *s, size_t n) {
    if (!s) return 0;
    jv_t v = { s, s + n, 0 };
    if (!jv_value(&v)) return 0;
    jv_ws(&v);
    return v.p == v.e;
}
