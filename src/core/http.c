/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "http.h"
#include "json.h"
#include "log.h"
#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

/* own ctype helpers: isalnum/isalpha are real imports on the PS5 libc and not in the verified import list */
static int c_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int c_digit(int c) { return c >= '0' && c <= '9'; }
static int c_alnum(int c) { return c_alpha(c) || c_digit(c); }


#ifdef MSG_NOSIGNAL
#define MSG_NOSIGNAL_COMPAT MSG_NOSIGNAL
#else
#define MSG_NOSIGNAL_COMPAT 0   /* host (macOS): main() ignores SIGPIPE */
#endif

static void copy_trim(char *dst, size_t cap, const char *s, size_t n) {
    while (n && (*s == ' ' || *s == '\t')) { s++; n--; }
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
    if (n >= cap) n = cap - 1;
    memcpy(dst, s, n); dst[n] = 0;
}

size_t http_body_limit(const char *path) {
    if (!strcmp(path, "/api/v1/background")) return 4 * 1024 * 1024;
    if (!strcmp(path, "/api/v1/icons")) return 256 * 1024;
    if (!strcmp(path, "/api/v1/import") || !strcmp(path, "/api/v1/config")) return 1024 * 1024;
    return HTTP_MAX_BODY;
}

int http_parse_request(const char *buf, size_t len, http_req_t *r) {
    memset(r, 0, sizeof *r);
    r->content_length = -1;
    const char *end = NULL;
    for (size_t i = 0; i + 3 < len; i++)
        if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') { end = buf + i; break; }
    if (!end) return len >= HTTP_MAX_HEADER ? -2 : 0;
    size_t hlen = (size_t)(end - buf) + 4;
    if (hlen > HTTP_MAX_HEADER) return -2;

    /* request line: METHOD SP target SP HTTP/1.x */
    const char *p = buf, *le = memchr(buf, '\r', (size_t)(end - buf) + 1);
    const char *sp1 = memchr(p, ' ', (size_t)(le - p));
    if (!sp1 || sp1 == p || (size_t)(sp1 - p) >= sizeof r->method) return -1;
    for (const char *q = p; q < sp1; q++) if (!isupper((unsigned char)*q)) return -1;
    memcpy(r->method, p, (size_t)(sp1 - p));
    const char *t = sp1 + 1, *sp2 = memchr(t, ' ', (size_t)(le - t));
    if (!sp2 || *t != '/' || le - sp2 < 9 || memcmp(sp2 + 1, "HTTP/1.", 7)) return -1;
    const char *qm = memchr(t, '?', (size_t)(sp2 - t));
    const char *pe = qm ? qm : sp2;
    if ((size_t)(pe - t) >= sizeof r->path) return -1;
    memcpy(r->path, t, (size_t)(pe - t));
    if (qm) {
        if ((size_t)(sp2 - qm - 1) >= sizeof r->query) return -1;
        memcpy(r->query, qm + 1, (size_t)(sp2 - qm - 1));
    }
    for (const char *c = r->path; *c; c++) if ((unsigned char)*c <= 0x20 || *c == 0x7f) return -1;

    /* headers */
    p = le + 2;
    while (p < end + 2) {
        const char *e = memchr(p, '\r', (size_t)(end + 2 - p));
        if (!e || e == p) break;
        const char *colon = memchr(p, ':', (size_t)(e - p));
        if (!colon || colon == p) return -1;
        size_t kn = (size_t)(colon - p);
        const char *v = colon + 1; size_t vn = (size_t)(e - v);
#define HDR(name) (kn == sizeof(name) - 1 && !strncasecmp(p, name, kn))
        if (HDR("Host")) copy_trim(r->host, sizeof r->host, v, vn);
        else if (HDR("Origin")) copy_trim(r->origin, sizeof r->origin, v, vn);
        else if (HDR("Referer")) copy_trim(r->referer, sizeof r->referer, v, vn);
        else if (HDR("X-PS5Dash-Request")) copy_trim(r->xreq, sizeof r->xreq, v, vn);
        else if (HDR("Sec-Fetch-Site")) copy_trim(r->fetch_site, sizeof r->fetch_site, v, vn);
        else if (HDR("If-None-Match")) copy_trim(r->inm, sizeof r->inm, v, vn);
        else if (HDR("Content-Type")) copy_trim(r->ctype, sizeof r->ctype, v, vn);
        else if (HDR("Accept-Encoding")) {
            for (size_t i = 0; i + 4 <= vn; i++) if (!strncasecmp(v + i, "gzip", 4)) { r->gzip_ok = 1; break; }
        }
        else if (HDR("Transfer-Encoding")) return -1;          /* chunked bodies not supported */
        else if (HDR("Content-Length")) {
            char tmp[24]; copy_trim(tmp, sizeof tmp, v, vn);
            if (!tmp[0]) return -1;
            char *ep; errno = 0;
            long cl = strtol(tmp, &ep, 10);
            if (*ep || cl < 0 || errno) return -1;
            if (r->content_length >= 0 && r->content_length != cl) return -1;
            r->content_length = cl;
        }
#undef HDR
        p = e + 2;
    }
    if (r->content_length > (long)http_body_limit(r->path)) return -3;
    return (int)hlen;
}

static int hexv(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int http_url_decode(const char *in, size_t n, char *out, size_t cap) {
    size_t o = 0;
    if (!cap) return -1;
    for (size_t i = 0; i < n; i++) {
        int c = (unsigned char)in[i];
        if (c == '+') c = ' ';
        else if (c == '%' && i + 2 < n && hexv(in[i + 1]) >= 0 && hexv(in[i + 2]) >= 0) {
            c = hexv(in[i + 1]) * 16 + hexv(in[i + 2]); i += 2;
        }
        if (o + 1 >= cap) { out[o] = 0; return -1; }
        out[o++] = (char)c;
    }
    out[o] = 0;
    return (int)o;
}

int http_query_get(const char *query, const char *key, char *out, size_t cap) {
    size_t kl = strlen(key);
    const char *p = query;
    while (p && *p) {
        const char *amp = strchr(p, '&');
        size_t seg = amp ? (size_t)(amp - p) : strlen(p);
        const char *eq = memchr(p, '=', seg);
        size_t nl = eq ? (size_t)(eq - p) : seg;
        if (nl == kl && !memcmp(p, key, kl)) {
            if (!eq) { if (cap) out[0] = 0; return 0; }
            return http_url_decode(eq + 1, seg - nl - 1, out, cap);
        }
        p = amp ? amp + 1 : NULL;
    }
    return -1;
}

/* exact authority match against Host (Payload Manager rules): http:// only, no prefix/suffix tricks, no userinfo */
static int same_origin(const char *value, const char *host, int referer) {
    if (!value || !host || !host[0] || strncmp(value, "http://", 7)) return 0;
    for (const unsigned char *p = (const unsigned char *)host; *p; p++)
        if (!c_alnum(*p) && *p != '.' && *p != '-' && *p != ':' && *p != '[' && *p != ']') return 0;
    const char *authority = value + 7;
    size_t n = strcspn(authority, "/?#");
    if (strlen(host) != n || strncasecmp(authority, host, n)) return 0;
    return referer ? (!authority[n] || authority[n] == '/') : authority[n] == 0;
}

int http_mutation_allowed(const http_req_t *r) {
    if (!strcmp(r->fetch_site, "cross-site")) return 0;
    if (r->origin[0]) return same_origin(r->origin, r->host, 0);
    if (r->referer[0]) return same_origin(r->referer, r->host, 1);
    return !strcmp(r->xreq, "1");
}

const http_route_t *http_route_find(const http_route_t *routes, size_t n, const char *method,
                                    const char *path, int *status) {
    int path_seen = 0;
    for (size_t i = 0; i < n; i++) {
        const char *rp = routes[i].path;
        size_t rl = strlen(rp);
        int match = (rl && rp[rl - 1] == '*') ? !strncmp(path, rp, rl - 1) : !strcmp(path, rp);
        if (!match) continue;
        path_seen = 1;
        if (!strcmp(method, routes[i].method) || (!strcmp(method, "HEAD") && !strcmp(routes[i].method, "GET")))
            return &routes[i];
    }
    if (status) *status = path_seen ? 405 : 404;
    return NULL;
}

const char *http_status_text(int code) {
    switch (code) {
    case 200: return "OK"; case 201: return "Created"; case 202: return "Accepted"; case 204: return "No Content";
    case 304: return "Not Modified"; case 409: return "Conflict"; case 415: return "Unsupported Media Type";
    case 422: return "Unprocessable Entity"; case 428: return "Precondition Required"; case 501: return "Not Implemented";
    case 400: return "Bad Request"; case 403: return "Forbidden"; case 404: return "Not Found";
    case 405: return "Method Not Allowed"; case 408: return "Request Timeout"; case 413: return "Payload Too Large";
    case 431: return "Request Header Fields Too Large"; case 500: return "Internal Server Error";
    case 503: return "Service Unavailable"; case 504: return "Gateway Timeout";
    default: return "Unknown";
    }
}

int http_write_all(int fd, const void *buf, size_t len) {
    const char *p = buf;
    while (len) {
        ssize_t w = send(fd, p, len, MSG_NOSIGNAL_COMPAT);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        p += w; len -= (size_t)w;
    }
    return 0;
}

int http_send(int fd, int code, const char *ctype, const char *extra, const void *body, size_t len) {
    return http_send_cached(fd, code, ctype, extra, body, len, 0);
}

int http_send_cached(int fd, int code, const char *ctype, const char *extra, const void *body, size_t len, int immutable) {
    char h[768];
    int n = snprintf(h, sizeof h,
                     "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Cache-Control: %s\r\nX-PS5Dash: 1\r\nConnection: close\r\n%s\r\n",
                     code, http_status_text(code), ctype ? ctype : "text/plain", len,
                     immutable ? "public, max-age=31536000, immutable" : "no-cache", extra ? extra : "");
    if (n < 0 || (size_t)n >= sizeof h) return -1;
    if (http_write_all(fd, h, (size_t)n)) return -1;
    return len ? http_write_all(fd, body, len) : 0;
}

int http_send_json(int fd, int code, const char *json) {
    return http_send(fd, code, "application/json; charset=utf-8", NULL, json, strlen(json));
}

int http_send_error_detail(int fd, int code, const char *error_code, const char *detail) {
    jbuf_t j; jb_init(&j);
    jb_obj_begin(&j); jb_key(&j, "error"); jb_obj_begin(&j);
    jb_kv_str(&j, "code", error_code);
    if (detail) jb_kv_str(&j, "detail", detail);
    jb_obj_end(&j); jb_obj_end(&j);
    int rc = http_send_json(fd, code, j.oom ? "{\"error\":{\"code\":\"oom\"}}" : j.buf);
    jb_free(&j);
    return rc;
}

int http_send_error(int fd, int code, const char *error_code) { return http_send_error_detail(fd, code, error_code, NULL); }

int http_listen(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 64)) {
        int e = errno; close(fd); errno = e; return -1;
    }
    return fd;
}

typedef struct { http_server_t *srv; int fd; } conn_job_t;
static pthread_mutex_t g_conn_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_conn_active;

static void handle_conn(http_server_t *s, int fd) {
    char *buf = malloc(HTTP_MAX_HEADER + HTTP_MAX_BODY + 1);
    if (!buf) { http_send_error(fd, 503, "oom"); return; }
    size_t got = 0;
    http_req_t r;
    int hl = 0;
    for (;;) {
        hl = http_parse_request(buf, got, &r);
        if (hl != 0) break;
        ssize_t n = recv(fd, buf + got, HTTP_MAX_HEADER - got, 0);
        if (n <= 0) { if (n < 0 && errno == EINTR) continue; free(buf); return; }   /* closed or timeout */
        got += (size_t)n;
    }
    if (hl < 0) {
        http_send_error(fd, hl == -2 ? 431 : hl == -3 ? 413 : 400,
                        hl == -2 ? "header_too_large" : hl == -3 ? "body_too_large" : "bad_request");
        if (hl == -3) {   /* drain (bounded) so the client reads the 413 instead of a connection reset */
            long left = r.content_length > 16L * 1024 * 1024 ? 16L * 1024 * 1024 : r.content_length;
            left -= (long)got;
            while (left > 0) {
                ssize_t n = recv(fd, buf, HTTP_MAX_HEADER, 0);
                if (n <= 0) break;
                left -= n;
            }
        }
        free(buf); return;
    }
    size_t want = r.content_length > 0 ? (size_t)r.content_length : 0;
    if ((size_t)hl + want > HTTP_MAX_HEADER + HTTP_MAX_BODY) {      /* upload: grow the buffer */
        char *nb = realloc(buf, (size_t)hl + want + 1);
        if (!nb) { http_send_error(fd, 503, "oom"); free(buf); return; }
        buf = nb;
    }
    while (got < (size_t)hl + want) {
        ssize_t n = recv(fd, buf + got, (size_t)hl + want - got, 0);
        if (n <= 0) { if (n < 0 && errno == EINTR) continue; http_send_error(fd, 408, "timeout"); free(buf); return; }
        got += (size_t)n;
    }
    buf[(size_t)hl + want] = 0;
    r.body = buf + hl;
    r.body_len = want;

    int status = 404;
    const http_route_t *rt = http_route_find(s->routes, s->nroutes, r.method, r.path, &status);
    http_conn_t c = { fd, s->user };
    if (!rt) http_send_error(fd, status, status == 405 ? "method_not_allowed" : "not_found");
    else if (strcmp(r.method, "GET") && strcmp(r.method, "HEAD") && !http_mutation_allowed(&r))
        http_send_error(fd, 403, "forbidden");
    else rt->fn(&c, &r);
    free(buf);
}

static void *conn_thread(void *arg) {
    conn_job_t *j = arg;
    handle_conn(j->srv, j->fd);
    shutdown(j->fd, SHUT_WR);
    close(j->fd);
    free(j);
    pthread_mutex_lock(&g_conn_mu); g_conn_active--; pthread_mutex_unlock(&g_conn_mu);
    return NULL;
}

void http_swap_listen(http_server_t *s, int fd, int port) { s->swap_port = port; __sync_synchronize(); s->swap_fd1 = fd + 1; }

void http_serve(http_server_t *s) {
    while (!*s->quit) {
        if (s->swap_fd1) {
            __sync_synchronize();
            int nf = s->swap_fd1 - 1;
            s->swap_fd1 = 0;
            close(s->listen_fd);
            s->listen_fd = nf; s->port = s->swap_port;
        }
        struct pollfd pf = { s->listen_fd, POLLIN, 0 };
        pthread_mutex_lock(&g_conn_mu);
        int full = g_conn_active >= HTTP_MAX_CONN;
        pthread_mutex_unlock(&g_conn_mu);
        if (full) { usleep(5000); continue; }      /* all workers busy: leave new connections in the backlog */
        int pr = poll(&pf, 1, 250);
        if (pr <= 0) continue;
        int fd = accept(s->listen_fd, NULL, NULL);
        if (fd < 0) continue;
        struct timeval tv = { 5, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        pthread_mutex_lock(&g_conn_mu);
        int busy = g_conn_active >= HTTP_MAX_CONN;
        if (!busy) g_conn_active++;
        pthread_mutex_unlock(&g_conn_mu);
        if (busy) { http_send_error(fd, 503, "busy"); close(fd); continue; }
        conn_job_t *j = malloc(sizeof *j);
        pthread_t th;
        pthread_attr_t at;
        pthread_attr_init(&at);
            pthread_attr_setstacksize(&at, 256 * 1024);
        if (!j || (j->srv = s, j->fd = fd, pthread_create(&th, &at, conn_thread, j))) {
            free(j); close(fd);
            pthread_mutex_lock(&g_conn_mu); g_conn_active--; pthread_mutex_unlock(&g_conn_mu);
        } else pthread_detach(th);
        pthread_attr_destroy(&at);
    }
}
