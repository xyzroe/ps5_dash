/* SPDX-License-Identifier: GPL-3.0-or-later */
/* M1 host unit tests: JSON parser, request parser fuzz, router, CSRF, config validation/migration/atomic save,
   health hysteresis, registry, and 50 parallel requests against the real API server on an ephemeral port. */
#include "../src/core/api.h"
#include "../src/core/config.h"
#include "../src/core/health.h"
#include "../src/core/http.h"
#include "../src/core/jsonp.h"
#include "../src/core/log.h"
#include "../src/core/netclient.h"
#include "../src/core/registry.h"
#include "../src/core/static.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static jnode_t *P(const char *s) { return jp_parse(s, strlen(s), NULL, 0); }

static void t_jsonp(void) {
    jnode_t *n = P("{\"a\":[1,2.5,-3e2,true,false,null],\"s\":\"x\\u00e9\\ud83d\\ude00\\n\",\"o\":{\"k\":\"v\"},\"a\":7}");
    CHECK(n && n->t == JN_OBJ);
    CHECK(jp_num(n, "a", 0) == 7);                         /* duplicate key: last wins */
    CHECK(!strcmp(jp_str(n, "s", ""), "x\xc3\xa9\xf0\x9f\x98\x80\n"));
    CHECK(!strcmp(jp_str(jp_get(n, "o"), "k", ""), "v"));
    const jnode_t *a = n->child;
    CHECK(a->count == 6 && jp_at(a, 2)->n == -300 && jp_at(a, 3)->b == 1 && jp_at(a, 4)->b == 0 && jp_at(a, 5)->t == JN_NULL);
    jbuf_t j; jb_init(&j); jp_write(&j, jp_get(n, "o"));
    CHECK(!strcmp(j.buf, "{\"k\":\"v\"}"));
    jb_free(&j); jp_free(n);
    static const char *bad[] = { "", "{", "[1,]", "{\"a\"}", "{\"a\":1,}", "01", "1.", "\"\\x\"", "\"a", "tru", "[1] x",
                                 "\"\\ud800\"", "\"\\u0000\"", "{'a':1}", "\"\t\"", "1e999", NULL };
    for (int i = 0; bad[i]; i++) { jnode_t *b = P(bad[i]); CHECK(!b); jp_free(b); }
    char deep[200]; memset(deep, '[', 40); deep[40] = 0;
    char err[64]; CHECK(!jp_parse(deep, 40, err, sizeof err) && strstr(err, "deep"));
    CHECK(jp_is_int(jp_at(P("[5]"), 0)));   /* leak in a test is fine */
}

/* random and mutated requests must never crash and always give a defined result */
static void t_fuzz_parser(void) {
    static const char *seed = "POST /api/v1/tiles?x=1 HTTP/1.1\r\nHost: 10.0.0.2:10000\r\nOrigin: http://10.0.0.2:10000\r\n"
                              "Content-Length: 12\r\nAccept-Encoding: gzip\r\nIf-None-Match: W/\"s1\"\r\n\r\n";
    http_req_t r;
    CHECK(http_parse_request(seed, strlen(seed), &r) > 0 && r.gzip_ok && r.content_length == 12 && !strcmp(r.inm, "W/\"s1\""));
    char buf[600];
    unsigned x = 12345;
    int results[8] = { 0 };
    for (int it = 0; it < 200000; it++) {
        size_t n = strlen(seed);
        memcpy(buf, seed, n);
        int muts = 1 + (int)((x = x * 1103515245 + 12345) >> 16) % 6;
        for (int m = 0; m < muts; m++) {
            x = x * 1103515245 + 12345;
            size_t pos = (x >> 8) % n;
            buf[pos] = (char)(x >> 3);
        }
        if (it % 7 == 0) n = (x >> 4) % n;                 /* truncated */
        if (it % 11 == 0) for (size_t i = 0; i < n; i++) buf[i] = (char)((x = x * 1103515245 + 12345) >> 16);
        int rc = http_parse_request(buf, n, &r);
        results[rc > 0 ? 0 : -rc + 1 > 7 ? 7 : -rc + 1]++;
        if (rc > 0) { CHECK((size_t)rc <= n); CHECK(r.path[0] == '/'); CHECK(strlen(r.method) < sizeof r.method); }
    }
    CHECK(results[0] > 0 && results[2] > 0);               /* both accepted and rejected inputs were seen */
    /* oversize header and body limits */
    char *big = malloc(HTTP_MAX_HEADER + 10);
    memset(big, 'a', HTTP_MAX_HEADER + 9); big[HTTP_MAX_HEADER + 9] = 0;
    CHECK(http_parse_request(big, HTTP_MAX_HEADER + 9, &r) == -2);
    free(big);
    const char *cl = "PUT / HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n";
    CHECK(http_parse_request(cl, strlen(cl), &r) == -3);
    const char *te = "POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n";
    CHECK(http_parse_request(te, strlen(te), &r) == -1);
    const char *dup = "POST / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\n";
    CHECK(http_parse_request(dup, strlen(dup), &r) == -1);
}

static void t_router(void) {
    int st;
    CHECK(http_route_find(api_routes, api_nroutes, "GET", "/api/v1/state", &st) != NULL);
    CHECK(http_route_find(api_routes, api_nroutes, "PATCH", "/api/v1/tiles/man%3Au1", &st) != NULL);
    CHECK(http_route_find(api_routes, api_nroutes, "DELETE", "/api/v1/tiles/man:u1", &st) != NULL);
    const http_route_t *r = http_route_find(api_routes, api_nroutes, "POST", "/api/v1/nope", &st);
    CHECK(r && r->path[strlen(r->path) - 1] == '*');        /* API catch-all -> JSON 404 */
    CHECK(!http_route_find(api_routes, api_nroutes, "POST", "/index.html", &st) && st == 405);
    CHECK(http_route_find(api_routes, api_nroutes, "HEAD", "/assets/x.js", &st) != NULL);
    CHECK(static_find("/index.html") != NULL);
    const asset_t *a = static_find("/index.html");
    CHECK(a && !a->immutable && a->gz && a->etag[0] == '"');
    for (unsigned i = 0; i < g_nassets; i++) if (strstr(g_assets[i].path, "/assets/app-")) CHECK(g_assets[i].immutable);
}

static void t_csrf(void) {
    http_req_t r; memset(&r, 0, sizeof r);
    strcpy(r.host, "192.168.1.5:10000");
    CHECK(!http_mutation_allowed(&r));
    strcpy(r.xreq, "1"); CHECK(http_mutation_allowed(&r));
    strcpy(r.origin, "http://192.168.1.5:10000"); CHECK(http_mutation_allowed(&r));
    strcpy(r.origin, "http://192.168.1.5:10000/"); CHECK(!http_mutation_allowed(&r));
    strcpy(r.origin, "https://192.168.1.5:10000"); CHECK(!http_mutation_allowed(&r));
    strcpy(r.origin, "http://192.168.1.5"); CHECK(!http_mutation_allowed(&r));
    strcpy(r.origin, "http://192.168.1.5:100001"); CHECK(!http_mutation_allowed(&r));
    r.origin[0] = 0; strcpy(r.referer, "http://192.168.1.5:10000/x?y"); CHECK(http_mutation_allowed(&r));
    strcpy(r.referer, "http://192.168.1.5:10000.evil/"); CHECK(!http_mutation_allowed(&r));
    strcpy(r.referer, "http://192.168.1.5:10000/"); CHECK(http_mutation_allowed(&r));
    strcpy(r.host, "evil host"); CHECK(!http_mutation_allowed(&r));
}

static char g_tmp[128];
static int file_exists(const char *name) { char p[256]; snprintf(p, sizeof p, "%s/%s", g_tmp, name); struct stat st; return !stat(p, &st); }
static void write_file(const char *name, const char *s) { char p[256]; snprintf(p, sizeof p, "%s/%s", g_tmp, name); FILE *f = fopen(p, "w"); fputs(s, f); fclose(f); }

static void t_config(void) {
    char err[200];
    cfg_t *c = malloc(sizeof *c), *d = malloc(sizeof *d);
    /* validation */
    jnode_t *n = P("{\"schema_version\":1,\"rev\":3,\"settings\":{\"theme\":\"light\",\"tile_size\":\"l\"},"
                   "\"tiles\":[{\"id\":\"man:u4\",\"name\":{\"ru\":\"Mine (ru)\",\"en\":\"Mine\"},\"url\":\"http://{host}:8080/x\"}]}");
    CHECK(!cfg_from_json(c, n, err, sizeof err));
    CHECK(c->rev == 3 && !strcmp(c->s.theme, "light") && c->s.port == 10000 && c->ntiles == 1 && c->next_id == 5);
    CHECK(c->tiles[0].check_type == CHECK_HTTP && c->tiles[0].check_port == 8080 && !strcmp(c->tiles[0].check_path, "/"));
    jp_free(n);
    static const char *bad[] = {
        "{\"schema_version\":1,\"settings\":{\"theme\":\"pink\"}}",
        "{\"schema_version\":1,\"settings\":{\"accent\":\"red\"}}",
        "{\"schema_version\":1,\"settings\":{\"health_interval_s\":0}}",
        "{\"schema_version\":1,\"tiles\":[{\"id\":\"a\",\"name\":\"x\",\"url\":\"ftp://x\"}]}",
        "{\"schema_version\":1,\"tiles\":[{\"id\":\"a\",\"url\":\"http://x/\"}]}",
        "{\"schema_version\":1,\"tiles\":[{\"id\":\"a b\",\"name\":\"x\",\"url\":\"http://x/\"}]}",
        "{\"schema_version\":1,\"tiles\":[{\"id\":\"a\",\"name\":\"x\",\"url\":\"http://x/\"},{\"id\":\"a\",\"name\":\"y\",\"url\":\"http://y/\"}]}",
        "{\"schema_version\":1,\"tiles\":[{\"id\":\"a\",\"name\":\"x\",\"url\":\"http://x:99999/\"}]}",
        "{\"schema_version\":1,\"tiles\":[{\"id\":\"a\",\"name\":\"x\",\"url\":\"http://x/\",\"check\":{\"type\":\"udp\"}}]}",
        "{\"schema_version\":\"1\"}", "[]", NULL };
    for (int i = 0; bad[i]; i++) { n = P(bad[i]); CHECK(n && cfg_from_json(c, n, err, sizeof err) && err[0]); jp_free(n); }
    /* migration v0 -> v1: top-level settings, "title", plain-string names */
    n = P("{\"port\":10005,\"theme\":\"light\",\"tiles\":[{\"id\":\"man:u1\",\"title\":\"Old\",\"url\":\"http://{host}:81/\"}]}");
    CHECK(cfg_migrate(n) == 0);
    CHECK(jp_num(n, "schema_version", 0) == CFG_SCHEMA && jp_num(jp_get(n, "settings"), "port", 0) == 10005);
    CHECK(!cfg_from_json(c, n, err, sizeof err));
    CHECK(c->s.port == 10005 && !strcmp(c->s.theme, "light") && !strcmp(c->tiles[0].name, "{\"en\":\"Old\"}"));
    jp_free(n);
    n = P("{\"schema_version\":99}"); CHECK(cfg_migrate(n) == -2); CHECK(cfg_from_json(c, n, err, sizeof err) && strstr(err, "newer")); jp_free(n);
    /* partial tile update keeps the rest */
    n = P("{\"url\":\"http://{host}:9000/\"}");
    cfg_tile_t t = c->tiles[0];
    CHECK(!cfg_tile_from_json(&t, n, 1, err, sizeof err) && !strcmp(t.name, "{\"en\":\"Old\"}") && !strcmp(t.url, "http://{host}:9000/"));
    jp_free(n);
    CHECK(cfg_url_port("http://[::1]:85/") == 85 && cfg_url_port("https://a/") == 443 && cfg_url_port("http://a:0/") == -1 && cfg_url_port("x") == -1);

    /* save / load roundtrip, .bak, broken file, newer file */
    snprintf(g_tmp, sizeof g_tmp, "/tmp/ps5dash-test-%d", (int)getpid());
    mkdir(g_tmp, 0755);
    CHECK(cfg_load(g_tmp, d, err, sizeof err) == CFG_DEFAULTS && d->ntiles == 0);
    c->rev = 7;
    CHECK(!cfg_save(g_tmp, c, err, sizeof err) && file_exists("config.json") && !file_exists("config.json.tmp"));
    c->rev = 8;
    CHECK(!cfg_save(g_tmp, c, err, sizeof err) && file_exists("config.json.bak"));
    CHECK(cfg_load(g_tmp, d, err, sizeof err) == CFG_LOADED && d->rev == 8 && d->ntiles == 1 && !strcmp(d->tiles[0].url, c->tiles[0].url));
    jbuf_t a, b; jb_init(&a); jb_init(&b); cfg_write_json(&a, c); cfg_write_json(&b, d);
    CHECK(!strcmp(a.buf, b.buf));
    jb_free(&a); jb_free(&b);
    write_file("config.json", "{ broken");
    CHECK(cfg_load(g_tmp, d, err, sizeof err) == CFG_FROM_BAK && d->rev == 7 && file_exists("config.json.broken") && strstr(err, ".bak"));
    write_file("config.json", "{\"schema_version\":5}");
    CHECK(cfg_load(g_tmp, d, err, sizeof err) == CFG_NEWER && d->ntiles == 0);
    write_file("config.json", "{\"schema_version\":1,\"settings\":{\"theme\":7}}");
    write_file("config.json.bak", "nope");
    CHECK(cfg_load(g_tmp, d, err, sizeof err) == CFG_BROKEN && d->ntiles == 0 && strstr(err, "theme"));
    /* fix3: the real 12.60 case - a pinned unknown port saved without url, plus a tile beyond repair: the port-only
       tile gets {host} url, the hopeless one is dropped, every other tile is kept, original copied to .broken */
    {
        char bp[300]; snprintf(bp, sizeof bp, "%s/config.json.broken", g_tmp); unlink(bp);
    }
    write_file("config.json", "{\"schema_version\":2,\"rev\":3,\"tiles\":["
        "{\"id\":\"man:u1\",\"name\":{\"en\":\"A\"},\"url\":\"http://{host}:8080/\"},"
        "{\"id\":\"man:u2\",\"name\":{\"en\":\"B\"},\"url\":\"http://{host}:8081/\"},"
        "{\"id\":\"man:u3\",\"name\":{\"en\":\"Service :9050\"},\"check\":{\"type\":\"tcp\",\"port\":9050}},"
        "{\"id\":\"man:u4\",\"name\":{\"en\":\"Bad\"}},"
        "{\"id\":\"man:u5\",\"name\":{\"en\":\"C\"},\"url\":\"http://{host}:8082/\"}]}");
    int lr = cfg_load(g_tmp, d, err, sizeof err);
    CHECK(lr == CFG_REPAIRED && d->ntiles == 4 && d->rev == 3 && strstr(err, "man:u4") && file_exists("config.json.broken"));
    CHECK(cfg_tile_find(d, "man:u3") >= 0 && !strcmp(d->tiles[cfg_tile_find(d, "man:u3")].url, "http://{host}:9050/")
          && d->tiles[cfg_tile_find(d, "man:u3")].check_type == CHECK_HTTP && d->next_id == 6);   /* tcp -> http */
    /* ux4: "pinned" of old files is dropped; edits of found services may have no name/url, an unset check stays unset */
    n = P("{\"schema_version\":2,\"settings\":{\"show_unknown\":true},\"tiles\":[{\"id\":\"unk:9050\",\"hidden\":true,\"pinned\":true},"
          "{\"id\":\"sig:ftpsrv\",\"signatureId\":\"ftpsrv\",\"check\":{\"type\":\"none\",\"port\":2121},\"pinned\":false}]}");
    CHECK(!cfg_from_json(c, n, err, sizeof err) && c->ntiles == 2 && c->tiles[0].hidden && !cfg_tile_edited(&c->tiles[0]) && cfg_tile_edited(&c->tiles[1])); jp_free(n);
    CHECK(!cfg_save(g_tmp, c, err, sizeof err) && cfg_load(g_tmp, d, err, sizeof err) == CFG_LOADED && d->ntiles == 2);
    CHECK(!d->tiles[0].check_port && d->tiles[1].check_type == CHECK_NONE && d->tiles[1].check_port == 2121);
    jb_init(&a); cfg_write_json(&a, d); CHECK(!strstr(a.buf, "pinned") && !strstr(a.buf, "show_unknown")); jb_free(&a);
    /* the strict parser (PUT config import) still refuses the hopeless tile */
    n = P("{\"schema_version\":2,\"tiles\":[{\"id\":\"man:u4\",\"name\":{\"en\":\"Bad\"}}]}");
    CHECK(cfg_from_json(c, n, err, sizeof err) && strstr(err, "url: required")); jp_free(n);
    free(c); free(d);
}

struct reply_arg { int fd; const char *text; };
static void *reply_once(void *a) {   /* accept one connection, read the request, answer text, close */
    struct reply_arg *r = a; char b[512];
    int c = accept(r->fd, NULL, NULL);
    if (c < 0) return NULL;
    ssize_t n = recv(c, b, sizeof b, 0); (void)n;
    n = send(c, r->text, strlen(r->text), 0); (void)n;
    close(c);
    return NULL;
}

static void t_health(void) {
    health_t h = { .state = HS_CHECKING, .rtt_ms = -1 };
    CHECK(health_step(&h, 1, 3, 200, 1000, 5) && h.state == HS_ONLINE && h.next_ms == 6000 && h.rtt_ms == 3);
    CHECK(!health_step(&h, 0, -1, -1, 6000, 5) && h.state == HS_ONLINE && h.next_ms == 6000 + HEALTH_RETRY_MS);  /* one miss: retry */
    CHECK(!health_step(&h, 1, 4, 200, 7000, 5) && h.state == HS_ONLINE && h.fails == 0);                       /* back: no blink */
    CHECK(!health_step(&h, 0, -1, -1, 12000, 5));
    CHECK(health_step(&h, 0, -1, -1, 13000, 5) && h.state == HS_OFFLINE && h.next_ms == 13000 + HEALTH_OFFLINE_S * 1000);
    CHECK(!health_step(&h, 0, -1, -2, 43000, 5) && h.state == HS_OFFLINE);
    CHECK(health_step(&h, 1, 2, 200, 73000, 5) && h.state == HS_ONLINE);
    health_t u = { .state = HS_CHECKING, .rtt_ms = -1 };
    CHECK(health_step(&u, 0, -1, -1, 0, 5) && u.state == HS_OFFLINE);                                           /* first check fails: offline at once */
    /* real checks against a local listener */
    int fd = http_listen(0);
    struct sockaddr_in sa; socklen_t sl = sizeof sa; getsockname(fd, (struct sockaddr *)&sa, &sl);
    int port = ntohs(sa.sin_port), rtt, st;
    /* accepted, silent (backlog, never answered): alive -> online, status 0 */
    CHECK(health_check_http(port, "/", NULL, 0, 400, &rtt, &st) && rtt >= 0 && st == 0);
    close(fd);
    CHECK(!health_check_http(port, "/", NULL, 0, 400, &rtt, &st) && st == -1);          /* refused: offline */
    /* 9049 (LiveShell stop) is never connected to, by health, the HTTP client or the scanner */
    int lf = http_listen(9049);
    if (lf >= 0) {
        fcntl(lf, F_SETFL, fcntl(lf, F_GETFL, 0) | O_NONBLOCK);
        char nb[64];
        CHECK(!health_check_http(9049, "/", NULL, 0, 300, &rtt, &st));
        CHECK(net_http_req("GET", 9049, "/", NULL, 300, nb, sizeof nb) < 0);
        usleep(100000);
        CHECK(accept(lf, NULL, NULL) < 0);
        close(lf);
    } else printf("note: 9049 busy, never-connect listener check skipped\n");
    /* non-HTTP banner (FTP), HTTP 200, HTTP 503, HTTP 404 with an expect list */
    static const char *const replies[] = { "220 ftpsrv ready\r\n", "HTTP/1.1 200 OK\r\n\r\n", "HTTP/1.0 503 Busy\r\n\r\n",
                                           "HTTP/1.1 404 Not Found\r\n\r\n" };
    for (int i = 0; i < 4; i++) {
        fd = http_listen(0); sl = sizeof sa; getsockname(fd, (struct sockaddr *)&sa, &sl); port = ntohs(sa.sin_port);
        pthread_t th; struct reply_arg ra = { fd, replies[i] };
        pthread_create(&th, NULL, reply_once, &ra);
        int ex[1] = { 200 };
        int ok = health_check_http(port, "/", i == 3 ? ex : NULL, i == 3 ? 1 : 0, 1000, &rtt, &st);
        pthread_join(th, NULL); close(fd);
        if (i == 0) CHECK(ok && st == 0);
        if (i == 1) CHECK(ok && st == 200);
        if (i == 2) CHECK(!ok && st == 503);
        if (i == 3) CHECK(!ok && st == 404);
    }
}

static void t_registry(void) {
    const char *sig = "{\"schema_version\":1,\"signatures\":[{\"id\":\"tr\",\"name\":{\"en\":\"Transmission\"},\"url\":\"http://{host}:9091/\","
                      "\"kind\":\"http\",\"ports\":[{\"port\":9091,\"proto\":\"tcp\"}],\"match\":{\"http\":{\"path\":\"/transmission/rpc\"}}}]}";
    CHECK(registry_load_signatures(sig, strlen(sig)) == 1);
    cfg_tile_t t; memset(&t, 0, sizeof t);
    strcpy(t.id, "sig:tr"); strcpy(t.sig, "tr");
    cfg_tile_t r; registry_resolve(&t, &r);
    CHECK(!strcmp(r.name, "{\"en\":\"Transmission\"}") && r.check_type == CHECK_HTTP && r.check_port == 9091 && !strcmp(r.check_path, "/transmission/rpc"));
    cfg_t *c = calloc(1, sizeof *c); cfg_defaults(c);
    c->tiles[0] = t; c->ntiles = 1;
    registry_sync(c);
    health_t h; CHECK(registry_health("sig:tr", &h) && h.state == HS_CHECKING);
    reg_job_t j; CHECK(registry_next_due(0, &j) && j.port == 9091 && !registry_next_due(0, &j));   /* in flight */
    long rev = registry_rev();
    registry_report("sig:tr", j.gen, 1, 5, 200, 100);
    CHECK(registry_health("sig:tr", &h) && h.state == HS_ONLINE && registry_rev() > rev);
    registry_sync(c);                                    /* same check: state kept */
    CHECK(registry_health("sig:tr", &h) && h.state == HS_ONLINE);
    registry_report("sig:tr", j.gen, 0, -1, -1, 200);   /* stale generation: ignored */
    CHECK(registry_health("sig:tr", &h) && h.state == HS_ONLINE);
    free(c);
}

/* ---- 50 parallel requests against the real server ---- */
static int g_port;
static volatile int g_quit;
static void *serve_thread(void *a) { http_server_t *s = a; http_serve(s); return NULL; }

/* one request with optional body; returns status, body copied into out */
static int raw_req(const char *method, const char *path, const char *body, char *out, size_t cap) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons((unsigned short)g_port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    struct timeval tv = { 10, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    if (connect(fd, (struct sockaddr *)&a, sizeof a)) { close(fd); return -1; }
    char req[1024];
    int n = snprintf(req, sizeof req, "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-PS5Dash-Request: 1\r\nContent-Length: %zu\r\n\r\n%s",
                     method, path, g_port, body ? strlen(body) : 0, body ? body : "");
    send(fd, req, (size_t)n, 0);
    static __thread char raw[65536];
    size_t got = 0; ssize_t r;
    while (got < sizeof raw - 1 && (r = recv(fd, raw + got, sizeof raw - 1 - got, 0)) > 0) got += (size_t)r;
    raw[got] = 0;
    close(fd);
    const char *b = NULL;
    int st = net_http_split(raw, got, &b);
    if (out && cap) snprintf(out, cap, "%s", b ? b : "");
    return st;
}

typedef struct { int i, status; } job_t;
static void *client(void *arg) {
    job_t *j = arg;
    char body[200];
    if (j->i % 5 == 0) {
        snprintf(body, sizeof body, "{\"name\":\"T%d\",\"url\":\"http://{host}:%d/\",\"check\":{\"type\":\"none\"}}", j->i, 20000 + j->i);
        j->status = raw_req("POST", "/api/v1/tiles", body, NULL, 0);
    } else if (j->i % 5 == 1) j->status = raw_req("GET", "/", NULL, NULL, 0);
    else j->status = raw_req("GET", "/api/v1/state", NULL, NULL, 0);
    return NULL;
}

static void t_parallel(void) {
    char dir[160];
    snprintf(dir, sizeof dir, "%s/srv", g_tmp);
    mkdir(dir, 0755);
    api_ctx_t ctx = { "ps5-dash", "test", "host", 0, 0, 0, time(NULL), &g_quit };
    api_init(&ctx, dir);
    int fd = http_listen(0);
    struct sockaddr_in sa; socklen_t sl = sizeof sa; getsockname(fd, (struct sockaddr *)&sa, &sl);
    g_port = ntohs(sa.sin_port);
    api_set_server(g_port, g_port, 0);
    static http_server_t s; s.listen_fd = fd; s.port = g_port; s.routes = api_routes; s.nroutes = api_nroutes; s.quit = &g_quit;
    pthread_t st; pthread_create(&st, NULL, serve_thread, &s);
    enum { N = 50 };
    pthread_t th[N]; job_t jobs[N];
    for (int i = 0; i < N; i++) { jobs[i].i = i; jobs[i].status = 0; pthread_create(&th[i], NULL, client, &jobs[i]); }
    int ok = 0;
    for (int i = 0; i < N; i++) { pthread_join(th[i], NULL); if (jobs[i].status == 200 || jobs[i].status == 201) ok++; else fprintf(stderr, "  req %d -> %d\n", i, jobs[i].status); }
    CHECK(ok == N);
    char out[65536];
    CHECK(raw_req("GET", "/api/v1/config", NULL, out, sizeof out) == 200);
    jnode_t *cfg = P(out);
    CHECK(cfg && jp_get(cfg, "tiles")->count == N / 5 && jp_num(cfg, "rev", 0) == N / 5);
    jp_free(cfg);
    /* conflicts and errors over the wire */
    CHECK(raw_req("PUT", "/api/v1/settings", "{\"rev\":1,\"theme\":\"light\"}", out, sizeof out) == 409 && strstr(out, "rev_conflict"));
    CHECK(raw_req("PUT", "/api/v1/settings", "{\"theme\":\"pink\"}", out, sizeof out) == 422 && strstr(out, "theme"));
    CHECK(raw_req("PUT", "/api/v1/settings", "{\"theme\":\"light\"}", out, sizeof out) == 200 && strstr(out, "\"light\""));
    CHECK(raw_req("PUT", "/api/v1/config", "{\"schema_version\":1}", out, sizeof out) == 428);
    CHECK(raw_req("PATCH", "/api/v1/tiles/nope", "{}", out, sizeof out) == 404);
    CHECK(raw_req("POST", "/api/v1/scan", "{\"mode\":\"bogus\"}", out, sizeof out) == 422);
    CHECK(raw_req("POST", "/api/v1/tiles", "{bad", out, sizeof out) == 400 && strstr(out, "invalid_json"));
    g_quit = 1;
    pthread_join(st, NULL);
    close(fd);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    log_open(NULL);
    t_jsonp();
    t_fuzz_parser();
    t_router();
    t_csrf();
    t_config();
    t_health();
    t_registry();
    t_parallel();
    char cmd[200]; snprintf(cmd, sizeof cmd, "rm -rf %s", g_tmp); if (system(cmd)) {}
    printf("test_m1: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
