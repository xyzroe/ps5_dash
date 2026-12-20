/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Minimal HTTP/1.1 server: request parser, router, CSRF check, one thread per connection (bounded),
   Connection: close. POSIX only, builds on the host for tests and on PS5 with the payload SDK. */
#ifndef PS5DASH_HTTP_H
#define PS5DASH_HTTP_H
#include <stddef.h>

#define HTTP_MAX_HEADER 8192
#define HTTP_MAX_BODY   (64 * 1024)      /* default; see http_body_limit() */
#define HTTP_MAX_CONN   24     /* worker threads; SSE streams take at most SSE_MAX_CLIENTS of them */

typedef struct {
    char method[8];
    char path[256];        /* decoded? no: raw path without query, must start with '/' */
    char query[512];       /* raw query string (without '?'), may be empty */
    char host[128];
    char origin[160];
    char referer[256];
    char xreq[8];          /* X-PS5Dash-Request */
    char fetch_site[24];   /* Sec-Fetch-Site */
    char inm[80];          /* If-None-Match */
    char ctype[80];        /* Content-Type */
    int gzip_ok;           /* Accept-Encoding contains gzip */
    long content_length;   /* -1 = none */
    const char *body;      /* set by the server after reading the body */
    size_t body_len;
} http_req_t;

/* >0: complete header block, returns its length incl. the blank line; 0: need more data;
   -1: malformed; -2: header too large; -3: body too large (Content-Length > HTTP_MAX_BODY) */
/* body limit for a path: uploads (icons 256 KB, background 4 MB) and config import (1 MB) get more */
size_t http_body_limit(const char *path);
int http_parse_request(const char *buf, size_t len, http_req_t *r);
/* value of `key` in an x-www-form-urlencoded query, decoded; returns length or -1 if absent */
int http_query_get(const char *query, const char *key, char *out, size_t cap);
int http_url_decode(const char *in, size_t n, char *out, size_t cap);
/* 1 if a state-changing request may proceed (same rules as Payload Manager's http_server.c): Sec-Fetch-Site
   cross-site -> no; Origin present -> must be exactly http://<Host>; else Referer present -> http://<Host>/...;
   else X-PS5Dash-Request: 1. CSRF protection only, not authentication. */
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
/* same, Cache-Control: immutable (1 year) when immutable != 0 */
int http_send_cached(int fd, int code, const char *ctype, const char *extra, const void *body, size_t len, int immutable);
int http_send_json(int fd, int code, const char *json);
int http_send_error(int fd, int code, const char *error_code);  /* {"error":{"code":"<code>"}} */
int http_send_error_detail(int fd, int code, const char *error_code, const char *detail);
int http_write_all(int fd, const void *buf, size_t len);

typedef struct {
    int listen_fd;
    int port;
    const http_route_t *routes;
    size_t nroutes;
    volatile int *quit;    /* loop ends when *quit != 0 */
    void *user;
    volatile int swap_fd1;  /* != 0: another thread bound a new listening socket (fd + 1); the loop switches to it */
    volatile int swap_port;
} http_server_t;

/* bind 0.0.0.0:port with SO_REUSEADDR; returns fd or -1 (errno kept) */
int http_listen(int port);
/* accept loop (poll 250 ms so *quit is noticed); returns when *quit is set */
void http_serve(http_server_t *s);
/* hands a new listening socket to a running http_serve (port reclaim); the old one is closed by the loop */
void http_swap_listen(http_server_t *s, int fd, int port);
#endif
