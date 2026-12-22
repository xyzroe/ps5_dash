/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "pldmgr.h"
#include "netif.h"
#include "svcprobe.h"
#include "jsonp.h"
#include "log.h"
#include "netclient.h"
#include "sse.h"
#include "media.h"
#include <dirent.h>
#include <sys/stat.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define PM_CACHE      64
#define PM_TASKS      8
#define PM_INFO_EVERY (10 * 60)    /* s, while PM is usable */
#define PM_RETRY_EVERY 30          /* s, while PM is missing / API off (no manual refresh any more) */
#define PM_BODY_CAP   (16 * 1024)
#define T_INFO        5000
#define T_STATUS      20000
#define T_LAUNCH      30000
#define T_CATALOG     20000
#define CAT_CAP       (2 * 1024 * 1024)   /* repository_payloads (descriptions, release notes) */
#define ICONS_CAP     (4 * 1024 * 1024)   /* repository_icons: data URIs <= 12 KB each */
#define ICON_FILES    128
#define LAUNCH_GRACE  20          /* s: hide "launch" after a successful launch until health sees the service */

static long long mono_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- tiny HTTP client to <ip>:<port> (no body); tick(arg, elapsed_s) about every 2 s while waiting ---- */
typedef void (*tick_fn)(void *arg, int elapsed_s);
static int wait_fd(int fd, short ev, long long deadline, long long start, tick_fn tick, void *arg, long long *last_tick) {
    for (;;) {
        long long now = mono_ms(), left = deadline - now;
        if (left <= 0) return -2;
        if (tick && now - *last_tick >= 2000) { *last_tick = now; tick(arg, (int)((now - start) / 1000)); }
        struct pollfd pf = { fd, ev, 0 };
        int pr = poll(&pf, 1, (int)(left < 1000 ? left : 1000));
        if (pr > 0) return 0;
        if (pr < 0 && errno != EINTR) return -1;
    }
}

/* one exchange; the raw reply (malloc'd, <= rawcap) goes to *raw_out, *body_out points into it */
static int pm_http_ex(const char *ip, int port, const char *method, const char *path, int timeout_ms, size_t rawcap,
                      char **raw_out, const char **body_out, tick_fn tick, void *arg) {
    *raw_out = NULL; *body_out = NULL;
    long long start = mono_ms(), deadline = start + timeout_ms, last = start;
    if (probe_port_is_never(port)) return -1;   /* LiveShell stop port: never connect */
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons((unsigned short)port);
    int rc = -1;
    char *raw = NULL;
    if (inet_pton(AF_INET, ip, &a.sin_addr) != 1) goto out;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) && errno != EINPROGRESS) goto out;
    if ((rc = wait_fd(fd, POLLOUT, deadline, start, tick, arg, &last))) goto out;
    rc = -1;
    int err = 0; socklen_t el = sizeof err;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) || err) goto out;
    char req[512];
    /* no Origin/Referer; Host = the interface address PM is reached on */
    int n = snprintf(req, sizeof req, "%s %s HTTP/1.1\r\nHost: %s:%d\r\nX-PLDMGR-Request: 1\r\nUser-Agent: ps5-dash\r\n"
                     "Content-Length: 0\r\nConnection: close\r\n\r\n", method, path, ip, port);
    if (n < 0 || (size_t)n >= sizeof req) { rc = -3; goto out; }
    for (int off = 0; off < n;) {
        if ((rc = wait_fd(fd, POLLOUT, deadline, start, tick, arg, &last))) goto out;
        ssize_t w = send(fd, req + off, (size_t)(n - off), 0);
        if (w < 0) { if (errno == EAGAIN || errno == EINTR) continue; rc = -1; goto out; }
        off += (int)w;
    }
    size_t rcap = rawcap, got = 0;
    raw = malloc(rcap + 1);
    if (!raw) { rc = -3; goto out; }
    for (;;) {
        if ((rc = wait_fd(fd, POLLIN, deadline, start, tick, arg, &last))) goto out;
        ssize_t r = recv(fd, raw + got, rcap - got, 0);
        if (r < 0) { if (errno == EAGAIN || errno == EINTR) continue; break; }
        if (r == 0) break;
        got += (size_t)r;
        if (got == rcap) break;
    }
    raw[got] = 0;
    const char *b = NULL;
    rc = net_http_split(raw, got, &b);
    if (rc > 0) { *raw_out = raw; *body_out = b; raw = NULL; }
out:
    free(raw);
    close(fd);
    return rc;
}

static int pm_http(const char *ip, int port, const char *method, const char *path, int timeout_ms,
                   char *body, size_t cap, tick_fn tick, void *arg) {
    char *raw; const char *b;
    if (cap) body[0] = 0;
    int rc = pm_http_ex(ip, port, method, path, timeout_ms, cap + 2048, &raw, &b, tick, arg);
    if (rc > 0 && cap) snprintf(body, cap, "%s", b);
    free(raw);
    return rc;
}

/* ---- pure helpers ---- */
void pldmgr_urlenc(const char *in, char *out, size_t cap) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (; *in && o + 4 < cap; in++) {
        unsigned char c = (unsigned char)*in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    if (cap) out[o] = 0;
}

void pldmgr_parse_error(const char *body, char *code, size_t cap) {
    code[0] = 0;
    jnode_t *n = jp_parse(body, strlen(body), NULL, 0);
    if (n && !jp_bool(n, "ok", 1)) snprintf(code, cap, "%s", jp_str(n, "error", "internal_error"));
    jp_free(n);
}

int pldmgr_parse_info(const char *body, char *version, size_t vcap, int *api, int *enabled) {
    jnode_t *n = jp_parse(body, strlen(body), NULL, 0);
    int rc = -1;
    if (n && n->t == JN_OBJ && jp_bool(n, "ok", 0)) {
        snprintf(version, vcap, "%s", jp_str(n, "version", ""));
        *api = (int)jp_num(n, "api", 0);
        *enabled = jp_bool(n, "enabled", 1);
        rc = 0;
    }
    jp_free(n);
    return rc;
}

int pldmgr_parse_status(const char *body, pm_status_t *st) {
    jnode_t *n = jp_parse(body, strlen(body), NULL, 0);
    st->installed = 0; st->nslots = 0; st->error[0] = 0;
    if (!n || n->t != JN_OBJ) { snprintf(st->error, sizeof st->error, "bad_reply"); jp_free(n); return -1; }
    if (!jp_bool(n, "ok", 0)) { snprintf(st->error, sizeof st->error, "%s", jp_str(n, "error", "internal_error")); jp_free(n); return -1; }
    st->installed = jp_bool(n, "installed", 0);
    const jnode_t *sl = jp_get(n, "slots");
    for (int i = 0; sl && sl->t == JN_ARR && i < sl->count && st->nslots < PM_MAX_SLOTS; i++) {
        const jnode_t *s = jp_at(sl, i);
        if (!s || s->t != JN_OBJ) continue;
        pm_slot_t *p = &st->slots[st->nslots++];
        snprintf(p->slot, sizeof p->slot, "%s", jp_str(s, "slot", ""));
        snprintf(p->kind, sizeof p->kind, "%s", jp_str(s, "kind", ""));
    }
    jp_free(n);
    return 0;
}

/* ---- state ---- */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static volatile int *g_quit;
static pldmgr_ids_fn g_ids;
static void (*g_change)(void);
static int g_port = PM_PORT_DEFAULT;
static int g_info_s = PM_INFO_EVERY, g_retry_s = PM_RETRY_EVERY;
static struct {
    int checked;              /* info answered at least once (or failed) */
    int reachable, api, enabled;
    char version[24], error[24], ip[48];
    time_t checked_at;
} g_pm;
static pm_status_t g_cache[PM_CACHE];
static int g_ncache;
static int g_kick;
static struct { int used, running; char task[16], tile[40], pm_id[PM_ID_MAX], action[8], slot[96]; time_t done_at; } g_task[PM_TASKS];
static unsigned g_task_seq;
static struct { char pm_id[PM_ID_MAX]; time_t at; } g_launched[PM_TASKS];

static void changed(void) { if (g_change) g_change(); }
void pldmgr_on_change(void (*cb)(void)) { g_change = cb; }
static void (*g_launch_cb)(const char *tile);
static void (*g_launched_cb)(const char *tile, const char *code, int elapsed_ms);
void pldmgr_on_launch(void (*begin)(const char *tile), void (*result)(const char *tile, const char *code, int elapsed_ms)) {
    g_launch_cb = begin; g_launched_cb = result;
}
void pldmgr_kick(void) { pthread_mutex_lock(&g_mu); g_kick = 1; pthread_cond_signal(&g_cv); pthread_mutex_unlock(&g_mu); }

static pm_status_t *cache_find(const char *id) {   /* lock held */
    for (int i = 0; i < g_ncache; i++) if (!strcmp(g_cache[i].id, id)) return &g_cache[i];
    return NULL;
}

/* usable = PM answered, API level >= 1 and enabled; else the error code for 503 */
static const char *api_unusable(void) {   /* lock held */
    if (!g_pm.reachable) return "pm_unavailable";
    if (g_pm.api < 1) return "pm_too_old";
    if (!g_pm.enabled) return "pm_api_disabled";
    return NULL;
}

static void fetch_info(void) {
    char ip[48], body[1024], ver[24] = "";
    netif_ip(ip, sizeof ip);
    int api = 0, en = 0;
    int st = pm_http(ip, g_port, "GET", "/api/v1/info", T_INFO, body, sizeof body, NULL, NULL);
    int ok = st == 200 && !pldmgr_parse_info(body, ver, sizeof ver, &api, &en);
    pthread_mutex_lock(&g_mu);
    int was = g_pm.reachable * 4 + g_pm.enabled * 2 + (g_pm.api >= 1);
    g_pm.checked = 1; g_pm.checked_at = time(NULL);
    snprintf(g_pm.ip, sizeof g_pm.ip, "%s", ip);
    g_pm.reachable = ok;
    if (ok) { g_pm.api = api; g_pm.enabled = en; snprintf(g_pm.version, sizeof g_pm.version, "%s", ver); g_pm.error[0] = 0; }
    else {
        g_pm.api = 0; g_pm.enabled = 0; g_pm.version[0] = 0;
        snprintf(g_pm.error, sizeof g_pm.error, "%s", st == -1 ? "connect_failed" : st == -2 ? "timeout" :
                 st == 404 ? "not_found" : "bad_reply");
    }
    int now = g_pm.reachable * 4 + g_pm.enabled * 2 + (g_pm.api >= 1);
    pthread_mutex_unlock(&g_mu);
    if (was != now) lg("pldmgr: %s:%d %s (api %d, enabled %d, %s)", ip, g_port, ok ? "available" : "unavailable", api, en, ok ? ver : g_pm.error);
    changed();
}

static void fetch_status(const char *id) {
    char ip[48], enc[3 * PM_ID_MAX + 1], path[256];
    char *body = malloc(PM_BODY_CAP);
    if (!body) return;
    netif_ip(ip, sizeof ip);
    pldmgr_urlenc(id, enc, sizeof enc);
    snprintf(path, sizeof path, "/api/v1/status?id=%s", enc);
    pm_status_t st; memset(&st, 0, sizeof st);
    snprintf(st.id, sizeof st.id, "%s", id);
    st.http = pm_http(ip, g_port, "GET", path, T_STATUS, body, PM_BODY_CAP, NULL, NULL);
    if (st.http > 0) { if (!pldmgr_parse_status(body, &st)) st.fetched = 1; }
    else snprintf(st.error, sizeof st.error, "%s", st.http == -2 ? "timeout" : "connect_failed");
    free(body);
    pthread_mutex_lock(&g_mu);
    pm_status_t *c = cache_find(id);
    if (!c && g_ncache < PM_CACHE) c = &g_cache[g_ncache++];
    if (c) {
        int keep = c->fetched && !st.fetched;   /* transient failure: keep the last good answer, note the error */
        if (keep) { snprintf(c->error, sizeof c->error, "%s", st.error); c->http = st.http; }
        else *c = st;
        if (!strcmp(st.error, "api_disabled")) g_pm.enabled = 0;
    }
    pthread_mutex_unlock(&g_mu);
}

/* ---- catalog (id, name, icon) and icons: PM's own UI routes /repository_payloads and /repository_icons ---- */
static pm_cat_t g_cat[PM_CAT_MAX];
static int g_ncat;
static char g_icon_dir[200];
static struct { char id[PM_ID_MAX]; char file[80]; } g_icon[ICON_FILES];   /* pm_id -> cached file */
static int g_nicon;

static int key_ok(const char *k) {
    size_t n = strlen(k);
    return n > 0 && n < 72 && strspn(k, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == n;
}

int pldmgr_parse_catalog(const char *body, pm_cat_t *out, int max) {
    jnode_t *n = jp_parse(body, strlen(body), NULL, 0);
    int cnt = 0;
    if (!n) return -1;
    const jnode_t *srcs = jp_get(n, "sources");
    /* single-source mode answers {"payloads": [...]} without sources */
    const jnode_t *one = srcs ? NULL : n;
    int ns = srcs && srcs->t == JN_ARR ? srcs->count : one ? 1 : 0;
    for (int si = 0; si < ns; si++) {
        const jnode_t *s = one ? one : jp_at(srcs, si);
        const char *sid = jp_str(s, "id", "default");
        const jnode_t *pl = jp_get(s, "payloads");
        for (int i = 0; pl && pl->t == JN_ARR && i < pl->count && cnt < max; i++) {
            const jnode_t *p = jp_at(pl, i);
            const char *id = jp_str(p, "id", "");
            if (!id[0] || strlen(id) >= PM_ID_MAX) continue;
            int dup = 0;
            for (int k = 0; k < cnt && !dup; k++) dup = !strcmp(out[k].id, id);
            if (dup) continue;
            pm_cat_t *c = &out[cnt++];
            memset(c, 0, sizeof *c);
            snprintf(c->id, sizeof c->id, "%s", id);
            snprintf(c->name, sizeof c->name, "%s", jp_str(p, "name", id));
            snprintf(c->source, sizeof c->source, "%s", jp_str(p, "source_id", sid));
            const char *k = jp_str(p, "icon_key", "");
            if (key_ok(k)) snprintf(c->icon_key, sizeof c->icon_key, "%s", k);
        }
    }
    jp_free(n);
    return cnt;
}

static int b64v(int c) {
    return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 :
           c == '+' ? 62 : c == '/' ? 63 : -1;
}

int pldmgr_find_icon(const char *icons_json, const char *key, unsigned char *out, size_t cap, size_t *len) {
    char needle[96];
    *len = 0;
    if (!key_ok(key)) return MT_NONE;
    snprintf(needle, sizeof needle, "\"%s\"", key);
    const char *p = strstr(icons_json, needle);
    if (!p) return MT_NONE;
    p += strlen(needle);
    while (*p == ' ' || *p == ':' || *p == '\n' || *p == '\r' || *p == '\t') p++;
    if (*p++ != '"' || strncmp(p, "data:image/", 11)) return MT_NONE;
    const char *comma = strchr(p, ',');
    if (!comma || comma - p > 40 || strncmp(comma - 7, ";base64", 7)) return MT_NONE;
    size_t n = 0; unsigned acc = 0; int bits = 0;
    for (p = comma + 1; *p && *p != '"'; p++) {
        if (*p == '=') continue;
        int v = b64v((unsigned char)*p);
        if (v < 0 || n >= cap) return MT_NONE;
        acc = (acc << 6) | (unsigned)v; bits += 6;
        if (bits >= 8) { bits -= 8; out[n++] = (unsigned char)(acc >> bits); }
    }
    if (*p != '"') return MT_NONE;
    int w = 0, h = 0, mt = media_sniff(out, n, &w, &h);
    if (mt == MT_SVG && !media_svg_safe((const char *)out, n)) return MT_NONE;
    if (mt != MT_NONE) *len = n;
    return mt;
}

static const char *const g_ext[] = { "", ".png", ".jpg", ".svg" };

static int icon_file_exists(const char *key, char *file, size_t cap) {
    char p[300]; struct stat st;
    for (int t = MT_PNG; t <= MT_SVG; t++) {
        snprintf(p, sizeof p, "%s/%s%s", g_icon_dir, key, g_ext[t]);
        if (!stat(p, &st) && S_ISREG(st.st_mode) && st.st_size > 0) { snprintf(file, cap, "%s%s", key, g_ext[t]); return 1; }
    }
    return 0;
}

static int icon_store(const char *key, int mt, const unsigned char *d, size_t n, char *file, size_t cap) {
    char p[300], tmp[310];
    snprintf(file, cap, "%s%s", key, g_ext[mt]);
    snprintf(p, sizeof p, "%s/%s", g_icon_dir, file);
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    int ok = fwrite(d, 1, n, f) == n;
    if (fclose(f)) ok = 0;
    if (!ok || rename(tmp, p)) { unlink(tmp); return -1; }
    return 0;
}

/* drop cached files no watched tile refers to (the directory stays bounded by the tiles) */
static void icon_gc(void) {
    DIR *d = opendir(g_icon_dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        int used = 0;
        pthread_mutex_lock(&g_mu);
        for (int i = 0; i < g_nicon && !used; i++) used = !strcmp(g_icon[i].file, e->d_name);
        pthread_mutex_unlock(&g_mu);
        if (!used) { char p[300]; snprintf(p, sizeof p, "%s/%s", g_icon_dir, e->d_name); unlink(p); }
    }
    closedir(d);
}

static void fetch_catalog(void) {
    char ip[48], *raw; const char *b;
    netif_ip(ip, sizeof ip);
    int st = pm_http_ex(ip, g_port, "GET", "/repository_payloads", T_CATALOG, CAT_CAP, &raw, &b, NULL, NULL);
    pm_cat_t *tmp = st == 200 ? malloc(sizeof g_cat) : NULL;
    int n = tmp ? pldmgr_parse_catalog(b, tmp, PM_CAT_MAX) : -1;
    if (n >= 0) {
        pthread_mutex_lock(&g_mu);
        memcpy(g_cat, tmp, sizeof *tmp * (size_t)n); g_ncat = n;
        pthread_mutex_unlock(&g_mu);
    } else lg("pldmgr: catalog not available (%d)", st);
    free(tmp); free(raw);
}

/* icons of the watched ids: cached file, else fetched once per catalog source */
static void fetch_icons(char (*ids)[PM_ID_MAX], int nids) {
    if (!g_icon_dir[0]) return;
    struct { char id[PM_ID_MAX], key[72], src[64], file[80]; } want[ICON_FILES];
    int nw = 0;
    pthread_mutex_lock(&g_mu);
    for (int k = 0; k < nids && nw < ICON_FILES; k++)
        for (int i = 0; i < g_ncat; i++)
            if (!strcmp(g_cat[i].id, ids[k]) && g_cat[i].icon_key[0]) {
                snprintf(want[nw].id, PM_ID_MAX, "%s", ids[k]); snprintf(want[nw].key, 72, "%s", g_cat[i].icon_key);
                snprintf(want[nw].src, 64, "%s", g_cat[i].source); want[nw].file[0] = 0; nw++; break;
            }
    int have_cat = g_ncat > 0;
    pthread_mutex_unlock(&g_mu);
    for (int i = 0; i < nw; i++) icon_file_exists(want[i].key, want[i].file, sizeof want[i].file);
    unsigned char *buf = malloc(16 * 1024);
    char ip[48]; netif_ip(ip, sizeof ip);
    for (int i = 0; i < nw && buf && !*g_quit; i++) {
        if (want[i].file[0]) continue;
        char enc[200], path[260], *raw; const char *b;
        pldmgr_urlenc(want[i].src, enc, sizeof enc);
        snprintf(path, sizeof path, "/repository_icons?source=%s", enc);
        int st = pm_http_ex(ip, g_port, "GET", path, T_CATALOG, ICONS_CAP, &raw, &b, NULL, NULL);
        for (int k = i; k < nw && st == 200; k++) {     /* every id of this source from the same answer */
            if (want[k].file[0] || strcmp(want[k].src, want[i].src)) continue;
            size_t len; int mt = pldmgr_find_icon(b, want[k].key, buf, 16 * 1024, &len);
            if (mt != MT_NONE && !icon_store(want[k].key, mt, buf, len, want[k].file, sizeof want[k].file))
                lg("pldmgr: icon of %s cached (%zu bytes)", want[k].id, len);
            else if (!want[k].file[0]) snprintf(want[k].file, sizeof want[k].file, "-");   /* no usable icon: don't retry now */
        }
        if (st != 200) lg("pldmgr: icons of source %s not available (%d)", want[i].src, st);
        free(raw);
    }
    free(buf);
    int changed_ = 0;
    pthread_mutex_lock(&g_mu);
    int nn = 0;
    for (int i = 0; i < nw; i++) if (want[i].file[0] && want[i].file[0] != '-') nn++;
    changed_ = nn != g_nicon;
    g_nicon = 0;
    for (int i = 0; i < nw; i++) {
        if (!want[i].file[0] || want[i].file[0] == '-') continue;
        int j = g_nicon++;
        if (strcmp(g_icon[j].file, want[i].file) || strcmp(g_icon[j].id, want[i].id)) changed_ = 1;
        snprintf(g_icon[j].id, PM_ID_MAX, "%s", want[i].id); snprintf(g_icon[j].file, 80, "%s", want[i].file);
    }
    pthread_mutex_unlock(&g_mu);
    if (have_cat) icon_gc();
    if (changed_) changed();
}

/* status of every watched id (+ catalog and icons); drops cache entries no tile refers to any more */
static void fetch_all(int catalog) {
    char (*ids)[PM_ID_MAX] = calloc(PM_CACHE, PM_ID_MAX);
    if (!ids) return;
    int n = g_ids ? g_ids(ids, PM_CACHE) : 0;
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < g_ncache;) {
        int used = 0;
        for (int k = 0; k < n && !used; k++) used = !strcmp(ids[k], g_cache[i].id);
        if (used) i++; else g_cache[i] = g_cache[--g_ncache];
    }
    int usable = !api_unusable(), reachable = g_pm.reachable, ncat = g_ncat;
    pthread_mutex_unlock(&g_mu);
    for (int k = 0; k < n && usable && !*g_quit; k++) fetch_status(ids[k]);
    if (reachable && (catalog || !ncat) && !*g_quit) fetch_catalog();
    if (reachable && !*g_quit) fetch_icons(ids, n);
    free(ids);
    changed();
}

static void *pm_thread(void *arg) {
    (void)arg;
    time_t next_info = 0;
    while (!*g_quit) {
        time_t now = time(NULL);
        pthread_mutex_lock(&g_mu);
        int kick = g_kick;
        g_kick = 0;
        pthread_mutex_unlock(&g_mu);
        if (now >= next_info) {
            fetch_info();
            pthread_mutex_lock(&g_mu); int ok = !api_unusable(); pthread_mutex_unlock(&g_mu);
            next_info = time(NULL) + (ok ? g_info_s : g_retry_s);
            fetch_all(1);
        } else if (kick) fetch_all(0);
        pthread_mutex_lock(&g_mu);
        if (!g_kick && !*g_quit) {
            struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 1;
            pthread_cond_timedwait(&g_cv, &g_mu, &ts);
        }
        pthread_mutex_unlock(&g_mu);
    }
    return NULL;
}

int pldmgr_start(volatile int *quit, pldmgr_ids_fn ids, int port, const char *icon_dir) {
    g_quit = quit; g_ids = ids;
    const char *env = getenv("PS5DASH_PM_PORT");   /* host tests only */
    if (env && atoi(env) > 0) port = atoi(env);
    g_port = port > 0 ? port : PM_PORT_DEFAULT;
    env = getenv("PS5DASH_PM_INFO_S");              /* host tests only: info/catalog interval */
    if (env && atoi(env) > 0) g_info_s = g_retry_s = atoi(env);
    if (icon_dir) snprintf(g_icon_dir, sizeof g_icon_dir, "%s", icon_dir);
    pthread_t th; pthread_attr_t at;
    pthread_attr_init(&at); pthread_attr_setstacksize(&at, 192 * 1024);
    int rc = pthread_create(&th, &at, pm_thread, NULL);
    pthread_attr_destroy(&at);
    if (rc) return -1;
    pthread_detach(th);
    return 0;
}

/* ---- JSON for GET state ---- */
static int recently_launched(const char *id) {   /* lock held */
    time_t now = time(NULL);
    for (int i = 0; i < PM_TASKS; i++)
        if (g_launched[i].pm_id[0] && !strcmp(g_launched[i].pm_id, id) && now - g_launched[i].at < LAUNCH_GRACE) return 1;
    return 0;
}
static int task_running_for(const char *pm_id) {   /* lock held */
    for (int i = 0; i < PM_TASKS; i++) if (g_task[i].used && g_task[i].running && !strcmp(g_task[i].pm_id, pm_id)) return i;
    return -1;
}

void pldmgr_state_json(jbuf_t *j) {
    pthread_mutex_lock(&g_mu);
    const char *why = api_unusable();
    jb_obj_begin(j);
    jb_kv_bool(j, "checked", g_pm.checked);
    jb_kv_bool(j, "available", g_pm.checked && !why);
    jb_kv_bool(j, "reachable", g_pm.reachable);
    jb_kv_bool(j, "enabled", g_pm.enabled);
    jb_kv_int(j, "api", g_pm.api);
    jb_kv_str(j, "version", g_pm.version[0] ? g_pm.version : NULL);
    jb_kv_str(j, "error", g_pm.checked && why ? why : NULL);
    jb_kv_str(j, "detail", g_pm.error[0] ? g_pm.error : NULL);
    jb_kv_str(j, "host", g_pm.ip[0] ? g_pm.ip : NULL);
    jb_kv_int(j, "port", g_port);
    jb_kv_int(j, "checked_at", (long long)g_pm.checked_at);
    jb_kv_int(j, "catalog", g_ncat);
    jb_key(j, "tasks"); jb_arr_begin(j);
    for (int i = 0; i < PM_TASKS; i++) {
        if (!g_task[i].used || !g_task[i].running) continue;
        jb_val_comma(j); jb_obj_begin(j);
        jb_kv_str(j, "id", g_task[i].task); jb_kv_str(j, "tile", g_task[i].tile); jb_kv_str(j, "action", g_task[i].action);
        jb_obj_end(j);
    }
    jb_arr_end(j);
    jb_obj_end(j);
    pthread_mutex_unlock(&g_mu);
}

void pldmgr_catalog_json(jbuf_t *j) {
    pthread_mutex_lock(&g_mu);
    jb_obj_begin(j);
    jb_key(j, "payloads"); jb_arr_begin(j);
    for (int i = 0; i < g_ncat; i++) {
        jb_val_comma(j); jb_obj_begin(j);
        jb_kv_str(j, "id", g_cat[i].id); jb_kv_str(j, "name", g_cat[i].name);
        const pm_status_t *c = cache_find(g_cat[i].id);
        jb_kv_bool(j, "installed", c && c->installed);
        jb_obj_end(j);
    }
    jb_arr_end(j);
    jb_obj_end(j);
    pthread_mutex_unlock(&g_mu);
}

int pldmgr_icon_file(const char *pm_id, char *file, size_t cap) {
    int ok = 0;
    if (!pm_id || !pm_id[0]) return 0;
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < g_nicon && !ok; i++) if (!strcmp(g_icon[i].id, pm_id)) { snprintf(file, cap, "%s", g_icon[i].file); ok = 1; }
    pthread_mutex_unlock(&g_mu);
    return ok;
}

const char *pldmgr_icon_dir(void) { return g_icon_dir; }

int pldmgr_installed(const char *pm_id) {
    if (!pm_id || !pm_id[0]) return 0;
    pthread_mutex_lock(&g_mu);
    const pm_status_t *c = cache_find(pm_id);
    int r = c && c->installed;
    pthread_mutex_unlock(&g_mu);
    return r;
}

void pldmgr_tile_json(jbuf_t *j, const char *pm_id, int online, int *launch) {
    *launch = 0;
    if (!pm_id || !pm_id[0]) { jb_raw(j, "null", 4); return; }
    pthread_mutex_lock(&g_mu);
    const pm_status_t *c = cache_find(pm_id);
    int usable = !api_unusable();
    int t = task_running_for(pm_id);
    jb_obj_begin(j);
    jb_kv_str(j, "id", pm_id);
    jb_kv_bool(j, "known", c && c->fetched);
    jb_kv_bool(j, "installed", c && c->installed);
    jb_kv_str(j, "error", c && c->error[0] ? c->error : NULL);
    jb_kv_str(j, "task", t >= 0 ? g_task[t].action : NULL);
    jb_key(j, "slots"); jb_arr_begin(j);
    for (int i = 0; c && i < c->nslots; i++) {
        jb_val_comma(j); jb_obj_begin(j);
        jb_kv_str(j, "slot", c->slots[i].slot); jb_kv_str(j, "kind", c->slots[i].kind);
        jb_obj_end(j);
    }
    jb_arr_end(j);
    jb_obj_end(j);
    if (usable && c && c->installed && t < 0)
        *launch = online < 0 || (!online && !recently_launched(pm_id));   /* owner decision: hidden while the service runs */
    pthread_mutex_unlock(&g_mu);
}

/* ---- tasks ---- */
typedef struct { int idx; long long last; } task_arg_t;

static void task_event(int idx, const char *status, int elapsed, const char *code) {
    jbuf_t j; jb_init(&j);
    pthread_mutex_lock(&g_mu);
    jb_obj_begin(&j);
    jb_kv_str(&j, "id", g_task[idx].task); jb_kv_str(&j, "tile", g_task[idx].tile);
    jb_kv_str(&j, "pm_id", g_task[idx].pm_id); jb_kv_str(&j, "action", g_task[idx].action);
    pthread_mutex_unlock(&g_mu);
    jb_kv_str(&j, "status", status); jb_kv_int(&j, "elapsed_s", elapsed);
    jb_kv_str(&j, "code", code);
    jb_obj_end(&j);
    if (!j.oom) sse_publish("task", j.buf);
    jb_free(&j);
}

static void task_tick(void *arg, int elapsed) { task_arg_t *a = arg; task_event(a->idx, "running", elapsed, NULL); }

static void *task_thread(void *arg) {
    task_arg_t *a = arg;
    int idx = a->idx;
    char ip[48], enc[300], path[400], action[8], pm_id[PM_ID_MAX], tile[40];
    char *body = malloc(PM_BODY_CAP);
    pthread_mutex_lock(&g_mu);
    snprintf(action, sizeof action, "%s", g_task[idx].action);
    snprintf(pm_id, sizeof pm_id, "%s", g_task[idx].pm_id);
    snprintf(tile, sizeof tile, "%s", g_task[idx].tile);
    if (g_task[idx].slot[0]) { pldmgr_urlenc(g_task[idx].slot, enc, sizeof enc); snprintf(path, sizeof path, "/api/v1/%s?slot=%s", action, enc); }
    else { pldmgr_urlenc(pm_id, enc, sizeof enc); snprintf(path, sizeof path, "/api/v1/%s?id=%s", action, enc); }
    pthread_mutex_unlock(&g_mu);
    netif_ip(ip, sizeof ip);
    long long t0 = mono_ms();
    lg("pldmgr: %s %s", action, path);
    int st = body ? pm_http(ip, g_port, "POST", path, T_LAUNCH, body, PM_BODY_CAP, task_tick, a) : -3;
    int el_ms = (int)(mono_ms() - t0), el = el_ms / 1000;
    char code[24] = "";
    jnode_t *n = st > 0 && body ? jp_parse(body, strlen(body), NULL, 0) : NULL;
    int ok = n && n->t == JN_OBJ && jp_bool(n, "ok", 0);
    if (ok) ;
    else if (n) snprintf(code, sizeof code, "%s", jp_str(n, "error", "internal_error"));
    else snprintf(code, sizeof code, "%s", st == -2 ? "pm_timeout" : st == -1 ? "pm_unavailable" : "pm_bad_reply");
    jp_free(n);
    free(body);
    lg("pldmgr: %s %s -> %d %s (%d s)", action, pm_id, st, ok ? "ok" : code, el);
    pthread_mutex_lock(&g_mu);
    g_task[idx].running = 0; g_task[idx].done_at = time(NULL);
    if (ok) {
        int k = 0;
        for (int i = 0; i < PM_TASKS; i++) if (g_launched[i].at < g_launched[k].at) k = i;
        snprintf(g_launched[k].pm_id, sizeof g_launched[k].pm_id, "%s", pm_id); g_launched[k].at = time(NULL);
    }
    if (!strcmp(code, "api_disabled")) g_pm.enabled = 0;
    pthread_mutex_unlock(&g_mu);
    if (g_launched_cb) g_launched_cb(tile, ok ? NULL : code, el_ms);
    task_event(idx, ok ? "done" : "error", el, ok ? NULL : code);
    fetch_status(pm_id);     /* slots after the action */
    changed();
    pthread_mutex_lock(&g_mu); g_task[idx].used = 0; pthread_mutex_unlock(&g_mu);
    free(a);
    return NULL;
}

int pldmgr_launch(const char *tile_id, const char *pm_id, int online, const char *slot,
                  char *task_id, size_t cap, const char **err) {
    if (!pm_id || !pm_id[0]) { *err = "no_pm_id"; return 409; }
    if (slot && strlen(slot) >= sizeof g_task[0].slot) { *err = "bad_slot"; return 400; }
    pthread_mutex_lock(&g_mu);
    const char *why = g_pm.checked ? api_unusable() : "pm_unavailable";
    const pm_status_t *c = cache_find(pm_id);
    int code = 202, idx = -1;
    *err = NULL;
    if (why) { *err = why; code = 503; }
    else if (task_running_for(pm_id) >= 0) { *err = "busy"; code = 409; }
    else if (!c || !c->fetched) { *err = "pm_status_unknown"; code = 409; }
    else if (!c->installed) { *err = "not_installed"; code = 409; }
    else if (online) { *err = "already_running"; code = 409; }
    else {
        int found = !slot || !slot[0];
        for (int i = 0; i < c->nslots; i++) if (slot && slot[0] && !strcmp(slot, c->slots[i].slot)) found = 1;
        if (!found) { *err = "bad_slot"; code = 400; }
        else if ((!slot || !slot[0]) && c->nslots > 1) { *err = "ambiguous_slot"; code = 409; }
    }
    if (code == 202) {
        for (int i = 0; i < PM_TASKS && idx < 0; i++) if (!g_task[i].used) idx = i;
        if (idx < 0) { *err = "busy"; code = 409; }
    }
    if (code == 202) {
        g_task[idx].used = 1; g_task[idx].running = 1;
        snprintf(g_task[idx].task, sizeof g_task[idx].task, "t%u", ++g_task_seq);
        snprintf(g_task[idx].tile, sizeof g_task[idx].tile, "%s", tile_id);
        snprintf(g_task[idx].pm_id, sizeof g_task[idx].pm_id, "%s", pm_id);
        snprintf(g_task[idx].action, sizeof g_task[idx].action, "%s", "launch");
        snprintf(g_task[idx].slot, sizeof g_task[idx].slot, "%s", slot ? slot : "");
        snprintf(task_id, cap, "%s", g_task[idx].task);
    }
    pthread_mutex_unlock(&g_mu);
    if (code != 202) return code;
    task_arg_t *a = malloc(sizeof *a);
    if (g_launch_cb) g_launch_cb(tile_id);
    task_event(idx, "running", 0, NULL);   /* before the thread can publish its result */
    pthread_t th; pthread_attr_t at;
    pthread_attr_init(&at); pthread_attr_setstacksize(&at, 128 * 1024);
    int rc = a ? (a->idx = idx, a->last = 0, pthread_create(&th, &at, task_thread, a)) : -1;
    pthread_attr_destroy(&at);
    if (rc) {
        free(a);
        pthread_mutex_lock(&g_mu); g_task[idx].used = 0; g_task[idx].running = 0; pthread_mutex_unlock(&g_mu);
        if (g_launched_cb) g_launched_cb(tile_id, "task_failed", 0);
        *err = "task_failed"; return 503;
    }
    pthread_detach(th);
    changed();
    return 202;
}
