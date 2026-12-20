/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Small JSON DOM parser (strict RFC 8259, depth <= 32, UTF-8 output for \u escapes) and writer back into jbuf_t.
   Used for config.json, request bodies and the embedded signatures. Every node is one malloc; jp_free frees a tree. */
#ifndef PS5DASH_JSONP_H
#define PS5DASH_JSONP_H
#include "json.h"
#include <stddef.h>

typedef enum { JN_NULL, JN_BOOL, JN_NUM, JN_STR, JN_ARR, JN_OBJ } jtype_t;

typedef struct jnode {
    jtype_t t;
    char *key;              /* member name when the parent is an object */
    char *s;                /* JN_STR (NUL-terminated, may contain no NUL) */
    size_t slen;
    double n;               /* JN_NUM */
    int b;                  /* JN_BOOL */
    int count;              /* JN_ARR/JN_OBJ: number of children */
    struct jnode *child, *next;
} jnode_t;

/* NULL on error; err (may be NULL) gets "offset N: reason" */
jnode_t *jp_parse(const char *s, size_t n, char *err, size_t errcap);
void jp_free(jnode_t *n);

const jnode_t *jp_get(const jnode_t *obj, const char *key);     /* member or NULL (also if obj is not an object) */
const jnode_t *jp_at(const jnode_t *arr, int i);                /* element or NULL */
const char *jp_str(const jnode_t *obj, const char *key, const char *def);
double jp_num(const jnode_t *obj, const char *key, double def);
int jp_bool(const jnode_t *obj, const char *key, int def);
int jp_is_int(const jnode_t *n);                                /* JN_NUM with an integral value */

void jp_write(jbuf_t *j, const jnode_t *n);                     /* serialize (keys in original order) */
#endif
