/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "svcprobe.h"
#include "health.h"
#include "minire.h"
#include "netif.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

int probe_port_is_quiet(int port) {
    static const int q[] = { 9020, 9021, 3232, 9081, 9090, 47991 };
    for (size_t i = 0; i < sizeof q / sizeof *q; i++) if (q[i] == port) return 1;
    return 0;
}

volatile int probe_watch_port, probe_watch_sends;

void probe_free(probe_res_t *r) { free(r->body); r->body = NULL; r->blen = 0; }

static int connect_to(int port, long long deadline) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in a;
    netif_sockaddr(&a, port);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) && errno != EINPROGRESS) { close(fd); return -1; }
    struct pollfd pf = { fd, POLLOUT, 0 };
    long long left = deadline - health_now_ms();
    int e = 0; socklen_t el = sizeof e;
    if (left <= 0 || poll(&pf, 1, (int)left) <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &el) || e) { close(fd); return -1; }
    return fd;
}

/* reads into buf until EOF, cap-1 bytes or the deadline; returns bytes read */
static size_t read_until(int fd, char *buf, size_t cap, long long deadline, int first_only) {
    size_t got = 0;
    while (got < cap - 1) {
        long long left = deadline - health_now_ms();
        struct pollfd pf = { fd, POLLIN, 0 };
        if (left <= 0 || poll(&pf, 1, (int)left) <= 0) break;
        ssize_t n = recv(fd, buf + got, cap - 1 - got, 0);
        if (n <= 0) break;
        got += (size_t)n;
        if (first_only) break;
    }
    buf[got] = 0;
    return got;
}

static void first_line(const char *s, size_t n, char *out, size_t cap) {
    size_t k = 0;
    for (size_t i = 0; i < n && k + 1 < cap && s[i] != '\r' && s[i] != '\n'; i++)
        out[k++] = isprint((unsigned char)s[i]) ? s[i] : '?';
    out[k] = 0;
}

int probe_header(const probe_res_t *r, const char *name, char *out, size_t cap) {
    size_t nl = strlen(name);
    for (const char *p = r->headers; *p;) {
        const char *e = strchr(p, '\n');
        size_t ll = e ? (size_t)(e - p) : strlen(p);
        if (ll > nl && !strncasecmp(p, name, nl) && p[nl] == ':') {
            const char *v = p + nl + 1;
            while (*v == ' ' || *v == '\t') v++;
            size_t vl = (size_t)(p + ll - v);
            while (vl && (v[vl - 1] == '\r' || v[vl - 1] == ' ')) vl--;
            if (out && cap) { if (vl >= cap) vl = cap - 1; memcpy(out, v, vl); out[vl] = 0; }
            return 1;
        }
        if (!e) break;
        p = e + 1;
    }
    if (out && cap) out[0] = 0;
    return 0;
}

static void extract_title(const char *body, size_t n, char *out, size_t cap) {
    out[0] = 0;
    const char *t = NULL;
    for (size_t i = 0; i + 6 < n; i++) if (!strncasecmp(body + i, "<title", 6)) { t = body + i; break; }
    if (!t) return;
    const char *gt = memchr(t, '>', (size_t)(body + n - t));
    if (!gt) return;
    size_t k = 0; int sp = 1;
    for (const char *p = gt + 1; p < body + n && k + 1 < cap; p++) {
        if (*p == '<') break;
        if (isspace((unsigned char)*p)) { if (!sp) { out[k++] = ' '; sp = 1; } continue; }
        out[k++] = *p; sp = 0;
    }
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
}

static void parse_http(probe_res_t *r, char *raw, size_t n) {
    r->kind = PR_HTTP;
    r->status = atoi(raw + 9);
    char *he = strstr(raw, "\r\n\r\n");
    size_t hdr_end = he ? (size_t)(he - raw) : n;
    char *ls = memchr(raw, '\n', hdr_end);
    if (ls) {
        size_t hl = hdr_end - (size_t)(ls + 1 - raw);
        if (hl >= sizeof r->headers) hl = sizeof r->headers - 1;
        memcpy(r->headers, ls + 1, hl); r->headers[hl] = 0;
    }
    probe_header(r, "Server", r->server, sizeof r->server);
    probe_header(r, "WWW-Authenticate", r->auth, sizeof r->auth);
    size_t bo = he ? hdr_end + 4 : n;
    r->blen = n - bo;
    r->body = malloc(r->blen + 1);
    if (r->body) { memcpy(r->body, raw + bo, r->blen); r->body[r->blen] = 0; } else r->blen = 0;
    if (r->body) extract_title(r->body, r->blen, r->title, sizeof r->title);
}

int probe_port(int port, int quiet, const char *path, int timeout_ms, probe_res_t *r) {
    memset(r, 0, sizeof *r);
    r->port = port;
    if (!path || !*path) path = "/";
    snprintf(r->path, sizeof r->path, "%s", path);
    long long deadline = health_now_ms() + timeout_ms;
    int fd = connect_to(port, deadline);
    if (fd < 0) return r->kind = PR_CLOSED;
    r->kind = PR_TCP;
    if (quiet) { close(fd); return r->kind; }          /* quiet: never send, never read */
    char *raw = malloc(PROBE_MAX_BODY + 4096);
    if (!raw) { close(fd); return r->kind; }
    long long bdl = health_now_ms() + PROBE_BANNER_MS;
    if (bdl > deadline) bdl = deadline;
    size_t n = read_until(fd, raw, 512, bdl, 1);
    if (n > 0) {
        size_t more = read_until(fd, raw + n, 512 - n, health_now_ms() + 50, 1);
        n += more;
        if (!strncmp(raw, "HTTP/", 5) && n >= 12) parse_http(r, raw, n);
        else { r->kind = PR_BANNER; first_line(raw, n, r->banner, sizeof r->banner); }
        free(raw); close(fd);
        return r->kind;
    }
    char hip[48], req[512];
    netif_ip(hip, sizeof hip);
    int rl = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s:%d\r\nUser-Agent: ps5-dash-probe\r\nAccept: */*\r\n"
                      "Connection: close\r\n\r\n", path, hip, port);
    if (port == probe_watch_port) probe_watch_sends++;
    if (rl > 0 && (size_t)rl < sizeof req && send(fd, req, (size_t)rl, 0) == rl) {
        n = read_until(fd, raw, PROBE_MAX_BODY + 4096, deadline, 0);
        if (n >= 12 && !strncmp(raw, "HTTP/", 5)) parse_http(r, raw, n);
        else if (n > 0) { r->kind = PR_BANNER; first_line(raw, n, r->banner, sizeof r->banner); }
    }
    free(raw); close(fd);
    return r->kind;
}

/* ---- matching ---- */
static int sig_lists_port(const jnode_t *sig, int port) {
    const jnode_t *ps = jp_get(sig, "ports");
    for (const jnode_t *p = ps ? ps->child : NULL; p; p = p->next) if ((int)jp_num(p, "port", 0) == port) return 1;
    return 0;
}

static int rx_field(const jnode_t *o, const char *key, const char *text, int *nconds) {
    const jnode_t *v = jp_get(o, key);
    if (!v || v->t != JN_STR || !v->slen) return -1;          /* not specified */
    (*nconds)++;
    return mre_match(v->s, text, strlen(text));
}

int probe_score(const jnode_t *sig, const probe_res_t *r, const char *const *procs, int nprocs, int *ok) {
    *ok = 0;
    if (!sig || !r || r->kind == PR_CLOSED) return 0;
    const jnode_t *m = jp_get(sig, "match");
    int score = 0, strong_ok = 0;
    int in_ports = sig_lists_port(sig, r->port);
    if (in_ports) score++;
    if (jp_bool(sig, "quiet", 0)) {
        if (in_ports) { *ok = 1; return score + 1; }
        return 0;
    }
    const jnode_t *http = jp_get(m, "http");
    if (http && http->t != JN_OBJ) http = NULL;
    const char *banner = jp_str(m, "banner", NULL);
    if (banner && !*banner) banner = NULL;
    int want_http = http != NULL || (!banner && !strcmp(jp_str(sig, "kind", ""), "http"));
    if (r->kind == PR_HTTP) {
        if (!want_http) return 0;                              /* signature expects a banner service */
        const char *path = http ? jp_str(http, "path", "/") : "/";
        if (!path || !*path) path = "/";
        if (!strcmp(path, r->path)) {
            int nconds = 0, met = 0, failed = 0;
            const jnode_t *st = jp_get(http, "status");
            if (st && st->t == JN_NUM) { nconds++; if ((int)st->n == r->status) met++; else failed++; }
            else if (st && st->t == JN_ARR) {
                nconds++; int hit = 0;
                for (const jnode_t *x = st->child; x; x = x->next) if ((int)x->n == r->status) hit = 1;
                if (hit) met++; else failed++;
            } else if (r->status > 0 && r->status < 500) met++;  /* implicit: a sane HTTP reply */
            const jnode_t *hs = jp_get(http, "headers");
            for (const jnode_t *h = hs && hs->t == JN_OBJ ? hs->child : NULL; h; h = h->next) {
                char v[256];
                nconds++;
                if (probe_header(r, h->key, v, sizeof v) && (h->t != JN_STR || mre_match(h->s, v, strlen(v)))) met++; else failed++;
            }
            int x;
            if ((x = rx_field(http, "title", r->title, &nconds)) >= 0) { if (x) met++; else failed++; }
            if ((x = rx_field(http, "server", r->server, &nconds)) >= 0) { if (x) met++; else failed++; }
            if ((x = rx_field(http, "body", r->body ? r->body : "", &nconds)) >= 0) { if (x) met++; else failed++; }
            if (failed) return 0;                              /* an explicit condition contradicts */
            score += met;
            if (http && jp_bool(http, "strong", 0) && nconds > 0) strong_ok = 1;
        }
    } else if (r->kind == PR_BANNER) {
        if (!banner) return 0;
        if (mre_match(banner, r->banner, strlen(r->banner))) score++; else return 0;
    }
    const char *pr = jp_str(m, "process", NULL);
    if (pr && *pr && procs)
        for (int i = 0; i < nprocs; i++) if (procs[i] && mre_match(pr, procs[i], strlen(procs[i]))) { score++; break; }
    int min = (int)jp_num(m, "min", 2);
    if (min < 1) min = 1;
    *ok = score >= min || strong_ok;
    return score;
}

const jnode_t *probe_match(const jnode_t *sigs, const probe_res_t *r, const char *const *procs, int nprocs, int *score) {
    const jnode_t *best = NULL;
    int bs = 0, tie = 0;
    for (const jnode_t *s = sigs ? sigs->child : NULL; s; s = s->next) {
        int ok = 0, sc = probe_score(s, r, procs, nprocs, &ok);
        if (!ok) continue;
        if (sc > bs) { best = s; bs = sc; tie = 0; }
        else if (sc == bs && best && strcmp(jp_str(s, "id", ""), jp_str(best, "id", ""))) tie = 1;
    }
    if (score) *score = tie ? 0 : bs;
    return tie ? NULL : best;
}

int probe_sig_quiet_port(const jnode_t *sigs, int port) {
    for (const jnode_t *s = sigs ? sigs->child : NULL; s; s = s->next)
        if (jp_bool(s, "quiet", 0) && sig_lists_port(s, port)) return 1;
    return 0;
}

int probe_paths_for_port(const jnode_t *sigs, int port, const char **out, int max) {
    int n = 0;
    if (max < 1) return 0;
    out[n++] = "/";
    for (const jnode_t *s = sigs ? sigs->child : NULL; s && n < max; s = s->next) {
        if (!sig_lists_port(s, port)) continue;
        const char *p = jp_str(jp_get(jp_get(s, "match"), "http"), "path", NULL);
        if (!p || !*p || p[0] != '/') continue;
        int dup = 0;
        for (int i = 0; i < n; i++) if (!strcmp(out[i], p)) dup = 1;
        if (!dup) out[n++] = p;
    }
    return n;
}
