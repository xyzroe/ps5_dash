/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Minimal HTTP/1.1 server: request parser, router, CSRF check, one thread per connection (bounded),
   Connection: close. POSIX only, builds on the host for tests and on PS5 with the payload SDK. */
#ifndef PS5DASH_HTTP_H
#define PS5DASH_HTTP_H
#include <stddef.h>

#define HTTP_MAX_HEADER 8192
#define HTTP_MAX_BODY   (64 * 1024)
#define HTTP_MAX_CONN   16

typedef struct {
    char method[8];
    char path[256];        /* decoded? no: raw path without query, must start with '/' */
    char query[512];       /* raw query string (without '?'), may be empty */
    char host[128];
    char origin[160];
    char referer[256];
    char xreq[8];          /* X-PS5Dash-Request */
    long content_length;   /* -1 = none */
    const char *body;      /* set by the server after reading the body */
    size_t body_len;
} http_req_t;

/* >0: complete header block, returns its length incl. the blank line; 0: need more data;
   -1: malformed; -2: header too large; -3: body too large (Content-Length > HTTP_MAX_BODY) */
int http_parse_request(const char *buf, size_t len, http_req_t *r);
/* value of `key` in an x-www-form-urlencoded query, decoded; returns length or -1 if absent */
int http_query_get(const char *query, const char *key, char *out, size_t cap);
int http_url_decode(const char *in, size_t n, char *out, size_t cap);
/* 1 if a state-changing request may proceed: Origin/Referer host equals Host, or X-PS5Dash-Request: 1 */
int http_mutation_allowed(const http_req_t *r);

typedef struct http_conn { int fd; void *user; } http_conn_t;
typedef void (*http_handler_t)(http_conn_t *c, const http_req_t *r);
typedef struct {
    const char *method;    /* "GET", "POST", ... */
    const char *path;      /* exact path, or prefix if it ends with '*' */
    http_handler_t fn;
} http_route_t;

/* NULL + *status = 404 (no such path) or 405 (path exists with another method) */
const http_route_t *http_route_find(const http_route_t *routes, size_t n, const char *method,
                                    const char *path, int *status);

const char *http_status_text(int code);
/* full response with Content-Length; extra = additional header lines each ending in \r\n (or NULL) */
int http_send(int fd, int code, const char *ctype, const char *extra, const void *body, size_t len);
int http_send_json(int fd, int code, const char *json);
int http_send_error(int fd, int code, const char *error_code);  /* {"error":"<code>"} */
int http_write_all(int fd, const void *buf, size_t len);

typedef struct {
    int listen_fd;
    int port;
    const http_route_t *routes;
    size_t nroutes;
    volatile int *quit;    /* loop ends when *quit != 0 */
    void *user;
} http_server_t;

/* bind 0.0.0.0:port with SO_REUSEADDR; returns fd or -1 (errno kept) */
int http_listen(int port);
/* accept loop (poll 250 ms so *quit is noticed); returns when *quit is set */
void http_serve(http_server_t *s);
#endif
