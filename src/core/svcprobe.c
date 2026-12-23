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

/* LiveShell's stop port: ANY connection stops LiveShell 0.3 s later (liveshell_daemon.cpp stop_thread; the full scan
   of 0bf6fe7 on 12.60 did exactly that: sig:liveshell offline 50 s after the scan started). Never connected to. */
int probe_port_is_never(int port) { return port == 9049; }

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

static int probe_io(int port, int quiet, const char *path, int timeout_ms, int banner_ms, probe_res_t *r) {
    memset(r, 0, sizeof *r);
    r->port = port;
    if (probe_port_is_never(port)) return r->kind = PR_CLOSED;
    if (!path || !*path) path = "/";
    snprintf(r->path, sizeof r->path, "%s", path);
    long long deadline = health_now_ms() + timeout_ms;
    int fd = connect_to(port, deadline);
    if (fd < 0) return r->kind = PR_CLOSED;
    r->kind = PR_TCP;
    if (quiet) { close(fd); return r->kind; }          /* quiet: never send, never read */
    char *raw = malloc(PROBE_MAX_BODY + 4096);
    if (!raw) { close(fd); return r->kind; }
    long long bdl = health_now_ms() + banner_ms;
    if (bdl > deadline) bdl = deadline;
    size_t n = banner_ms > 0 ? read_until(fd, raw, 512, bdl, 1) : 0;
    if (n > 0) {
        size_t more = read_until(fd, raw + n, 512 - n, health_now_ms() + 50, 1);
        n += more;
        if (!strncmp(raw, "HTTP/", 5) && n >= 12) parse_http(r, raw, n);
        else { r->kind = PR_BANNER; r->telnet = (unsigned char)raw[0] == 0xff; first_line(raw, n, r->banner, sizeof r->banner); }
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
int probe_port(int port, int quiet, const char *path, int timeout_ms, probe_res_t *r) {
    return probe_io(port, quiet, path, timeout_ms, PROBE_BANNER_MS, r);
}
int probe_http(int port, const char *path, int timeout_ms, probe_res_t *r) { return probe_io(port, 0, path, timeout_ms, 0, r); }

/* ---- matching ---- */
const jnode_t *probe_sig_port(const jnode_t *sig, int port, int *index) {
    const jnode_t *ps = jp_get(sig, "ports");
    int i = 0;
    for (const jnode_t *p = ps ? ps->child : NULL; p; p = p->next, i++)
        if ((int)jp_num(p, "port", 0) == port && strcmp(jp_str(p, "proto", "tcp"), "udp")) { if (index) *index = i; return p; }
    return NULL;
}
static int sig_lists_port(const jnode_t *sig, int port) { return probe_sig_port(sig, port, NULL) != NULL; }

static int rx_field(const jnode_t *o, const char *key, const char *text, int *nconds) {
    const jnode_t *v = jp_get(o, key);
    if (!v || v->t != JN_STR || !v->slen) return -1;          /* not specified */
    (*nconds)++;
    return mre_match(v->s, text, strlen(text));
}

static int proc_hit(const jnode_t *m, const jnode_t *pe, const char *const *procs, int nprocs) {
    const char *pr = jp_str(pe, "process", NULL);        /* a port of its own process (Transmission 9091 / 9092) */
    if (!pr || !*pr) pr = jp_str(m, "process", NULL);
    if (pr && *pr && procs)
        for (int i = 0; i < nprocs; i++) if (procs[i] && mre_match(pr, procs[i], strlen(procs[i]))) return 1;
    return 0;
}

int probe_score(const jnode_t *sig, const probe_res_t *r, const char *const *procs, int nprocs, int *ok) {
    *ok = PM_NONE;
    if (!sig || !r || r->kind == PR_CLOSED) return 0;
    const jnode_t *m = jp_get(sig, "match");
    int score = 0, strong_ok = 0, evidence = 0, idx = 0, nconds = 0;
    const jnode_t *pe = probe_sig_port(sig, r->port, &idx);
    int in_ports = pe != NULL, child = in_ports && idx > 0;     /* child: a further port of the same service */
    if (in_ports) score++;
    if (jp_bool(sig, "quiet", 0)) {
        if (in_ports) { *ok = PM_KNOWN; return score + 1; }
        return 0;
    }
    int proc = proc_hit(m, pe, procs, nprocs);
    const jnode_t *http = jp_get(m, "http");
    if (http && http->t != JN_OBJ) http = NULL;
    const char *banner = jp_str(m, "banner", NULL);
    if (banner && !*banner) banner = NULL;
    int want_http = http != NULL || (!banner && !strcmp(jp_str(sig, "kind", ""), "http"));
    if (r->kind == PR_HTTP) {
        if (!want_http) return 0;                              /* signature expects a banner service */
        const jnode_t *ts = jp_get(m, "titles");
        int nt = ts && ts->t == JN_ARR ? ts->count : 0, hit = 0;
        for (const jnode_t *t = nt ? ts->child : NULL; t && !hit; t = t->next)
            if (t->t == JN_STR && r->title[0]) hit = mre_match(t->s, r->title, strlen(r->title));
        const char *path = http ? jp_str(http, "path", "/") : "/";
        if (!path || !*path) path = "/";
        if (hit) {
            score += 2; evidence = 1;
            if (jp_bool(m, "title_strong", 0)) strong_ok = 1;
        } else if (nt && r->title[0] && r->status == 200 && !proc && !strcmp(r->path, "/")) {
            return 0;                                          /* a page of something else on this port */
        } else if (child) {
            if (r->status > 0 && r->status < 500) score++;     /* the main port's conditions do not apply here */
        } else if (strcmp(path, r->path) && !strcmp(r->path, "/")) {
            if (r->status > 0 && r->status < 500) score++;     /* the page of a service whose proof is elsewhere (Kraken
                                                                  Mount's /kraken.appcache): a sane reply, no evidence */
        } else if (!strcmp(path, r->path)) {
            int met = 0, failed = 0;
            const jnode_t *st = jp_get(http, "status");
            if (st && st->t == JN_NUM) { if ((int)st->n == r->status) met++; else failed++; }
            else if (st && st->t == JN_ARR) {
                int in = 0;
                for (const jnode_t *x = st->child; x; x = x->next) if ((int)x->n == r->status) in = 1;
                if (in) met++; else failed++;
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
            if (nconds > 0) evidence = 1;
            if (nconds > 0 && (nconds > 1 || jp_bool(http, "strong", 0))) strong_ok = 1;
        }
    } else if (r->kind == PR_BANNER) {
        if (banner) {
            if (!mre_match(banner, r->banner, strlen(r->banner))) return 0;
            score++; evidence = 1;
            if (jp_bool(m, "banner_strong", 0)) strong_ok = 1;
        } else if (want_http && !child) return 0;              /* http signature, not an HTTP reply */
        else if (in_ports) score++;
    } else if (!want_http && in_ports && !banner) score++;     /* silent TCP service on its port */
    if (proc && in_ports) { score++; evidence = 1; }
    int min = (int)jp_num(m, "min", 2);
    if (min < 1) min = 1;
    if (evidence && ((in_ports && score >= min) || strong_ok)) *ok = PM_KNOWN;
    else if (in_ports && score >= 2) *ok = PM_MAYBE;           /* only the port number fits */
    return score;
}

static int conf_rank(const jnode_t *s) {
    const char *c = jp_str(s, "confidence", "medium");
    return jp_bool(s, "verified", 0) ? 3 : !strcmp(c, "high") ? 2 : !strcmp(c, "low") ? 0 : 1;
}

const jnode_t *probe_match_level(const jnode_t *sigs, const probe_res_t *r, const char *const *procs, int nprocs, int level, int *score) {
    const jnode_t *best = NULL;
    int bs = 0, bc = 0, tie = 0;
    for (const jnode_t *s = sigs ? sigs->child : NULL; s; s = s->next) {
        int ok = 0, sc = probe_score(s, r, procs, nprocs, &ok), c = conf_rank(s);
        if (ok != level) continue;
        if (!best || sc > bs || (sc == bs && c > bc)) { best = s; bs = sc; bc = c; tie = 0; }
        else if (sc == bs && c == bc && strcmp(jp_str(s, "id", ""), jp_str(best, "id", ""))) tie = 1;
    }
    if (score) *score = tie ? 0 : bs;
    return tie ? NULL : best;
}

const jnode_t *probe_match(const jnode_t *sigs, const probe_res_t *r, const char *const *procs, int nprocs, int *score) {
    return probe_match_level(sigs, r, procs, nprocs, PM_KNOWN, score);
}

/* ---- a useful name for something no signature knows ---- */
static int usable(const char *s) {
    static const char *const bad[] = { "^\\d\\d\\d", "^error", "^not found", "^index$", "^home$", "^untitled", "^document$",
        "^bad request", "^forbidden", "^unauthorized", "^ok$", "^loading", "^nginx$", "^welcome to nginx" };
    size_t n = strlen(s);
    if (n < 3) return 0;
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) if (mre_match(bad[i], s, n)) return 0;
    return 1;
}
/* quoted value after `key` in s ('realm="x"') */
static int quoted_after(const char *s, const char *key, char *out, size_t cap) {
    const char *p = strstr(s, key);
    if (!p) return 0;
    p += strlen(key);
    size_t k = 0;
    while (*p && *p != '"' && k + 1 < cap) out[k++] = *p++;
    out[k] = 0;
    return k >= 3;
}

int probe_autoname(const probe_res_t *r, char *out, size_t cap) {
    char v[96];
    out[0] = 0;
    if (r->kind == PR_BANNER) {
        const char *b = r->banner;
        if (!strncmp(b, "220", 3) && (b[3] == ' ' || b[3] == '-')) snprintf(out, cap, "%s: %.90s", mre_match("smtp", b, strlen(b)) ? "SMTP" : "FTP", b + 4);
        else if (!strncmp(b, "SSH-", 4)) snprintf(out, cap, "SSH: %.90s", b + 4);
        else if (!strncmp(b, "RFB ", 4)) snprintf(out, cap, "VNC (%.20s)", b);
        else if (r->telnet) snprintf(out, cap, "Telnet");
        else if (usable(b)) snprintf(out, cap, "%.100s", b);
        return out[0] != 0;
    }
    if (r->kind != PR_HTTP) return 0;
    if (r->title[0] && usable(r->title)) { snprintf(out, cap, "%s", r->title); return 1; }
    static const char *const xh[] = { "X-App-Name", "X-Application", "X-Service", "X-Server-Name" };
    for (size_t i = 0; i < sizeof xh / sizeof *xh; i++)
        if (probe_header(r, xh[i], v, sizeof v) && usable(v)) { snprintf(out, cap, "%s", v); return 1; }
    if (quoted_after(r->auth, "realm=\"", v, sizeof v) && usable(v)) { snprintf(out, cap, "%s", v); return 1; }
    if (r->status == 200 && r->body && r->blen) {
        if (!strncmp(r->body, "# HELP ", 7) || !strncmp(r->body, "# TYPE ", 7)) {
            size_t k = strcspn(r->body + 7, " \r\n");
            snprintf(out, cap, "Prometheus metrics (%.*s)", (int)(k > 60 ? 60 : k), r->body + 7);
            return 1;
        }
        if (r->body[0] == '{') {
            jnode_t *o = jp_parse(r->body, r->blen, NULL, 0);
            static const char *const keys[] = { "app", "name", "service", "application", "product", "server", "title" };
            for (size_t i = 0; o && !out[0] && i < sizeof keys / sizeof *keys; i++) {
                const char *s = jp_str(o, keys[i], NULL), *ver = jp_str(o, "version", NULL);
                if (s && strlen(s) < 64 && usable(s)) snprintf(out, cap, "%s%s%.20s", s, ver ? " " : "", ver ? ver : "");
            }
            jp_free(o);
            if (out[0]) return 1;
        }
        char ct[64];
        probe_header(r, "Content-Type", ct, sizeof ct);
        if (!strncasecmp(ct, "text/plain", 10)) {
            first_line(r->body, r->blen, v, sizeof v);
            if (usable(v) && !strchr(v, '?') && strlen(v) < 80) { snprintf(out, cap, "%s", v); return 1; }
        }
    }
    if (r->server[0] && usable(r->server)) { snprintf(out, cap, "%s", r->server); return 1; }
    return 0;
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
