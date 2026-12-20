/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "jsonp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *p, *b, *e; int depth; const char *why; } jp_t;

static jnode_t *nnew(jtype_t t) { jnode_t *n = calloc(1, sizeof *n); if (n) n->t = t; return n; }

void jp_free(jnode_t *n) {
    while (n) {
        jnode_t *nx = n->next;
        jp_free(n->child);
        free(n->key); free(n->s); free(n);
        n = nx;
    }
}

static void ws(jp_t *x) { while (x->p < x->e && (*x->p == ' ' || *x->p == '\t' || *x->p == '\n' || *x->p == '\r')) x->p++; }
static int hex4(const char *p, unsigned *out) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i]; v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    *out = v; return 1;
}
static size_t put_utf8(char *o, unsigned cp) {
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) { o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
    o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    o[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[3] = (char)(0x80 | (cp & 0x3F)); return 4;
}

/* parses a string at x->p ('"'); returns malloc'd decoded text */
static char *pstring(jp_t *x, size_t *len) {
    const char *s = ++x->p;
    size_t raw = 0;
    while (x->p < x->e && *x->p != '"') {
        if ((unsigned char)*x->p < 0x20) { x->why = "control character in string"; return NULL; }
        if (*x->p == '\\') x->p++;
        x->p++; raw++;
    }
    if (x->p >= x->e) { x->why = "unterminated string"; return NULL; }
    const char *end = x->p++;
    char *o = malloc((size_t)(end - s) + 1), *w = o;
    if (!o) { x->why = "out of memory"; return NULL; }
    for (const char *p = s; p < end; p++) {
        if (*p != '\\') { *w++ = *p; continue; }
        p++;
        switch (*p) {
        case '"': *w++ = '"'; break; case '\\': *w++ = '\\'; break; case '/': *w++ = '/'; break;
        case 'b': *w++ = '\b'; break; case 'f': *w++ = '\f'; break; case 'n': *w++ = '\n'; break;
        case 'r': *w++ = '\r'; break; case 't': *w++ = '\t'; break;
        case 'u': {
            unsigned cp;
            if (end - p < 5 || !hex4(p + 1, &cp)) goto bad;
            p += 4;
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                unsigned lo;
                if (end - p < 7 || p[1] != '\\' || p[2] != 'u' || !hex4(p + 3, &lo) || lo < 0xDC00 || lo > 0xDFFF) goto bad;
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                p += 6;
            } else if (cp >= 0xDC00 && cp <= 0xDFFF) goto bad;
            if (cp == 0) goto bad;                  /* no NUL inside C strings */
            w += put_utf8(w, cp);
            break;
        }
        default: goto bad;
        }
    }
    *w = 0;
    if (len) *len = (size_t)(w - o);
    (void)raw;
    return o;
bad:
    free(o); x->why = "bad escape"; return NULL;
}

static jnode_t *pvalue(jp_t *x);

static jnode_t *pcontainer(jp_t *x, int obj) {
    if (++x->depth > 32) { x->why = "nesting too deep"; return NULL; }
    jnode_t *n = nnew(obj ? JN_OBJ : JN_ARR), **tail;
    if (!n) { x->why = "out of memory"; return NULL; }
    tail = &n->child;
    char close = obj ? '}' : ']';
    x->p++; ws(x);
    if (x->p < x->e && *x->p == close) { x->p++; x->depth--; return n; }
    for (;;) {
        char *key = NULL;
        if (obj) {
            ws(x);
            if (x->p >= x->e || *x->p != '"') { x->why = "expected key"; goto fail; }
            if (!(key = pstring(x, NULL))) goto fail;
            ws(x);
            if (x->p >= x->e || *x->p != ':') { free(key); x->why = "expected ':'"; goto fail; }
            x->p++;
        }
        jnode_t *c = pvalue(x);
        if (!c) { free(key); goto fail; }
        c->key = key;
        *tail = c; tail = &c->next; n->count++;
        ws(x);
        if (x->p >= x->e) { x->why = "unexpected end"; goto fail; }
        if (*x->p == ',') { x->p++; continue; }
        if (*x->p == close) { x->p++; x->depth--; return n; }
        x->why = obj ? "expected ',' or '}'" : "expected ',' or ']'";
        goto fail;
    }
fail:
    jp_free(n); return NULL;
}

static int lit(jp_t *x, const char *w) {
    size_t l = strlen(w);
    if ((size_t)(x->e - x->p) < l || memcmp(x->p, w, l)) return 0;
    x->p += l; return 1;
}

static jnode_t *pvalue(jp_t *x) {
    ws(x);
    if (x->p >= x->e) { x->why = "unexpected end"; return NULL; }
    jnode_t *n;
    switch (*x->p) {
    case '{': return pcontainer(x, 1);
    case '[': return pcontainer(x, 0);
    case '"':
        if (!(n = nnew(JN_STR))) return NULL;
        if (!(n->s = pstring(x, &n->slen))) { free(n); return NULL; }
        return n;
    case 't': case 'f':
        if (!lit(x, "true") && !lit(x, "false")) break;
        if ((n = nnew(JN_BOOL))) n->b = x->p[-1] == 'e' && x->p[-2] == 'u';
        return n;
    case 'n':
        if (!lit(x, "null")) break;
        return nnew(JN_NULL);
    default: {
        const char *s = x->p;
        if (x->p < x->e && *x->p == '-') x->p++;
        if (x->p < x->e && *x->p == '0') x->p++;
        else { const char *d = x->p; while (x->p < x->e && *x->p >= '0' && *x->p <= '9') x->p++; if (d == x->p) break; }
        if (x->p < x->e && *x->p == '.') { x->p++; const char *d = x->p; while (x->p < x->e && *x->p >= '0' && *x->p <= '9') x->p++; if (d == x->p) break; }
        if (x->p < x->e && (*x->p == 'e' || *x->p == 'E')) {
            x->p++; if (x->p < x->e && (*x->p == '+' || *x->p == '-')) x->p++;
            const char *d = x->p; while (x->p < x->e && *x->p >= '0' && *x->p <= '9') x->p++; if (d == x->p) break;
        }
        char tmp[64]; size_t l = (size_t)(x->p - s);
        if (l >= sizeof tmp) { x->why = "number too long"; return NULL; }
        memcpy(tmp, s, l); tmp[l] = 0;
        if ((n = nnew(JN_NUM))) n->n = strtod(tmp, NULL);
        if (n && (n->n != n->n || n->n > 1e300 || n->n < -1e300)) { free(n); x->why = "number out of range"; return NULL; }
        return n;
    }
    }
    x->why = "unexpected character";
    return NULL;
}

jnode_t *jp_parse(const char *s, size_t n, char *err, size_t errcap) {
    if (err && errcap) err[0] = 0;
    if (!s) return NULL;
    jp_t x = { s, s, s + n, 0, NULL };
    jnode_t *r = pvalue(&x);
    if (r) { ws(&x); if (x.p != x.e) { jp_free(r); r = NULL; x.why = "trailing data"; } }
    if (!r && err && errcap) snprintf(err, errcap, "offset %ld: %s", (long)(x.p - x.b), x.why ? x.why : "out of memory");
    return r;
}

const jnode_t *jp_get(const jnode_t *o, const char *key) {
    if (!o || o->t != JN_OBJ) return NULL;
    const jnode_t *found = NULL;
    for (const jnode_t *c = o->child; c; c = c->next) if (!strcmp(c->key, key)) found = c;   /* last wins */
    return found;
}
const jnode_t *jp_at(const jnode_t *a, int i) {
    if (!a || a->t != JN_ARR || i < 0) return NULL;
    const jnode_t *c = a->child;
    while (c && i--) c = c->next;
    return c;
}
const char *jp_str(const jnode_t *o, const char *k, const char *def) { const jnode_t *v = jp_get(o, k); return v && v->t == JN_STR ? v->s : def; }
double jp_num(const jnode_t *o, const char *k, double def) { const jnode_t *v = jp_get(o, k); return v && v->t == JN_NUM ? v->n : def; }
int jp_bool(const jnode_t *o, const char *k, int def) { const jnode_t *v = jp_get(o, k); return v && v->t == JN_BOOL ? v->b : def; }
int jp_is_int(const jnode_t *n) { return n && n->t == JN_NUM && n->n > -1e15 && n->n < 1e15 && n->n == (double)(long long)n->n; }

void jp_write(jbuf_t *j, const jnode_t *n) {
    if (!n) { jb_puts(j, "null"); return; }
    switch (n->t) {
    case JN_NULL: jb_puts(j, "null"); break;
    case JN_BOOL: jb_puts(j, n->b ? "true" : "false"); break;
    case JN_NUM: if (jp_is_int(n)) jb_printf(j, "%lld", (long long)n->n); else jb_printf(j, "%.17g", n->n); break;
    case JN_STR: jb_str(j, n->s); break;
    case JN_ARR: case JN_OBJ:
        jb_puts(j, n->t == JN_ARR ? "[" : "{");
        for (const jnode_t *c = n->child; c; c = c->next) {
            if (c != n->child) jb_puts(j, ",");
            if (n->t == JN_OBJ) { jb_str(j, c->key); jb_puts(j, ":"); }
            jp_write(j, c);
        }
        jb_puts(j, n->t == JN_ARR ? "]" : "}");
        break;
    }
    j->need_comma = 1;
}
