/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host unit tests for src/core (+ probe routing). No framework: CHECK() counts failures. */
#include "../src/core/http.h"
#include "../src/core/instance.h"
#include "../src/core/json.h"
#include "../src/core/log.h"
#include "../src/core/netclient.h"
#include "../src/core/report.h"
#include "../src/core/task.h"
#include "../src/probe/probe.h"
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void t_json(void) {
    jbuf_t j; jb_init(&j);
    jb_obj_begin(&j);
    jb_kv_str(&j, "s", "a\"b\\c\n\x01");
    jb_kv_int(&j, "n", -5);
    jb_kv_bool(&j, "b", 1);
    jb_kv_raw(&j, "r", NULL);
    jb_key(&j, "arr"); jb_arr_begin(&j);
    for (int i = 0; i < 3; i++) { jb_val_comma(&j); jb_obj_begin(&j); jb_kv_int(&j, "i", i); jb_obj_end(&j); }
    jb_arr_end(&j);
    jb_kv_str(&j, "null", NULL);
    jb_obj_end(&j);
    CHECK(!strcmp(j.buf, "{\"s\":\"a\\\"b\\\\c\\n\\u0001\",\"n\":-5,\"b\":true,\"r\":null,"
                         "\"arr\":[{\"i\":0},{\"i\":1},{\"i\":2}],\"null\":null}"));
    CHECK(json_valid(j.buf, j.len));
    jb_free(&j);
    /* long printf path */
    jb_init(&j);
    char big[1000]; memset(big, 'x', sizeof big - 1); big[sizeof big - 1] = 0;
    jb_printf(&j, "%s", big);
    CHECK(j.len == 999);
    jb_free(&j);
    const char *ok[] = { "{}", "[]", "0", "-1.5e+3", "\"\\u00e9\"", " {\"a\":[1,true,null,{\"b\":\"c\"}]} ", "false" };
    const char *bad[] = { "", "{", "{\"a\"}", "[1,]", "01", "\"\x01\"", "{\"a\":1}x", "tru", "\"\\x\"", "[1 2]", "{1:2}", "-" };
    for (size_t i = 0; i < sizeof ok / sizeof *ok; i++) CHECK(json_valid(ok[i], strlen(ok[i])));
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) CHECK(!json_valid(bad[i], strlen(bad[i])));
    char deep[200]; memset(deep, '[', 100); memset(deep + 100, ']', 100);
    CHECK(!json_valid(deep, 200));           /* depth > 64 */
    CHECK(json_valid(deep + 40, 120));       /* depth 60 */
}

static void t_parse(void) {
    http_req_t r;
    const char *a = "GET /probe/api/run?id=S1&x=a%20b+c HTTP/1.1\r\nHost: 192.168.1.5:10000\r\n"
                    "Origin: http://192.168.1.5:10000\r\nX-PS5Dash-Request: 1 \r\nContent-Length: 4\r\n\r\nbody";
    int n = http_parse_request(a, strlen(a), &r);
    CHECK(n == (int)(strlen(a) - 4));
    CHECK(!strcmp(r.method, "GET") && !strcmp(r.path, "/probe/api/run") && !strcmp(r.query, "id=S1&x=a%20b+c"));
    CHECK(!strcmp(r.host, "192.168.1.5:10000") && !strcmp(r.xreq, "1") && r.content_length == 4);
    char v[32];
    CHECK(http_query_get(r.query, "id", v, sizeof v) == 2 && !strcmp(v, "S1"));
    CHECK(http_query_get(r.query, "x", v, sizeof v) == 5 && !strcmp(v, "a b c"));
    CHECK(http_query_get(r.query, "nope", v, sizeof v) == -1);
    CHECK(http_query_get("flag&k=1", "flag", v, sizeof v) == 0);
    CHECK(http_url_decode("%41%zz%4", 8, v, sizeof v) == 6 && !strcmp(v, "A%zz%4"));
    CHECK(http_url_decode("abcdef", 6, v, 4) == -1);
    /* incomplete / malformed / limits */
    CHECK(http_parse_request("GET / HTTP/1.1\r\nHost: x\r\n", 25, &r) == 0);
    const char *bad[] = { "get / HTTP/1.1\r\n\r\n", "GET x HTTP/1.1\r\n\r\n", "GET / FTP/1.0\r\n\r\n",
                          "GET / HTTP/1.1\r\nNoColon\r\n\r\n", "GET / HTTP/1.1\r\nContent-Length: -1\r\n\r\n",
                          "GET / HTTP/1.1\r\nContent-Length: 1x\r\n\r\n", "GET / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n",
                          "GET / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\n", "GET /\x01 HTTP/1.1\r\n\r\n" };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) CHECK(http_parse_request(bad[i], strlen(bad[i]), &r) == -1);
    CHECK(http_parse_request("POST / HTTP/1.1\r\nContent-Length: 999999\r\n\r\n", 44, &r) == -3);
    char *huge = malloc(HTTP_MAX_HEADER + 10);
    memset(huge, 'a', HTTP_MAX_HEADER + 10);
    CHECK(http_parse_request(huge, HTTP_MAX_HEADER + 10, &r) == -2);
    free(huge);
    /* path too long */
    char lp[400] = "GET /"; memset(lp + 5, 'p', 300); strcpy(lp + 305, " HTTP/1.1\r\n\r\n");
    CHECK(http_parse_request(lp, strlen(lp), &r) == -1);
}

static void t_csrf(void) {
    http_req_t r; memset(&r, 0, sizeof r);
    strcpy(r.host, "10.0.0.2:10000");
    CHECK(!http_mutation_allowed(&r));
    strcpy(r.origin, "http://10.0.0.2:10000"); CHECK(http_mutation_allowed(&r));
    strcpy(r.origin, "http://evil.example"); CHECK(!http_mutation_allowed(&r));
    strcpy(r.origin, "http://10.0.0.2:10000.evil"); CHECK(!http_mutation_allowed(&r));
    r.origin[0] = 0; strcpy(r.referer, "http://10.0.0.2:10000/probe"); CHECK(http_mutation_allowed(&r));
    strcpy(r.referer, "http://other/probe"); CHECK(!http_mutation_allowed(&r));
    strcpy(r.referer, "http://10.0.0.2:10000"); CHECK(http_mutation_allowed(&r));
    strcpy(r.referer, "http://10.0.0.2:10000@evil/"); CHECK(!http_mutation_allowed(&r));
    strcpy(r.xreq, "1"); CHECK(!http_mutation_allowed(&r));        /* a bad Referer is not rescued by the marker */
    r.referer[0] = 0; CHECK(http_mutation_allowed(&r));             /* no Origin/Referer: marker */
    strcpy(r.fetch_site, "cross-site"); CHECK(!http_mutation_allowed(&r));
    r.fetch_site[0] = 0; strcpy(r.origin, "null"); CHECK(!http_mutation_allowed(&r));
}

static void h_dummy(http_conn_t *c, const http_req_t *r) { (void)r; http_send_json(c->fd, 200, "{\"ok\":1}"); }
static void h_echo(http_conn_t *c, const http_req_t *r) { http_send(c->fd, 200, "text/plain", NULL, r->body, r->body_len); }
static void h_info(http_conn_t *c, const http_req_t *r) { (void)r; http_send_json(c->fd, 200, "{\"app\":\"ps5-dash-test\"}"); }
static volatile int g_srv_quit;
static void h_quit(http_conn_t *c, const http_req_t *r) { (void)r; http_send_json(c->fd, 202, "{}"); g_srv_quit = 1; }
static const http_route_t R[] = {
    { "GET", "/", h_dummy }, { "GET", "/api/v1/info", h_info }, { "POST", "/echo", h_echo },
    { "POST", "/api/v1/shutdown", h_quit }, { "GET", "/assets/*", h_dummy },
};

static void t_router(void) {
    int st = 0;
    CHECK(http_route_find(R, 5, "GET", "/", &st) == &R[0]);
    CHECK(http_route_find(R, 5, "HEAD", "/", &st) == &R[0]);
    CHECK(http_route_find(R, 5, "GET", "/assets/app.js", &st) == &R[4]);
    CHECK(!http_route_find(R, 5, "GET", "/echo", &st) && st == 405);
    CHECK(!http_route_find(R, 5, "GET", "/nothing", &st) && st == 404);
    CHECK(!http_route_find(R, 5, "GET", "/api/v1/infox", &st) && st == 404);
    CHECK(probe_spike_index("S1") == 0 && probe_spike_index("S8") >= 0 && probe_spike_index("S9") == -1);
    st = 0;
    CHECK(http_route_find(probe_routes, probe_nroutes, "POST", "/probe/api/run", &st) != NULL);
    CHECK(!http_route_find(probe_routes, probe_nroutes, "GET", "/probe/api/run", &st) && st == 405);
}

static void t_report(void) {
    report_reset();
    CHECK(!report_set("S1", 0, 12, "{\"count\":3}"));
    CHECK(!report_set("S2a", 1, 5, "{\"x\":[1,2]}"));
    CHECK(!report_set("S1", 2, 7, "{\"count\":4}"));        /* replace */
    CHECK(!report_set("BAD", 0, 1, "{oops"));               /* stored as ERROR + null */
    CHECK(report_set_client(0, "[1]", 3) == -1);            /* not an object */
    CHECK(report_set_client(0, "{\"a\":", 5) == -1);
    CHECK(!report_set_client(0, " {\"ua\":\"PlayStation 5\"}", 23));
    CHECK(!report_set_client(1, "{\"ua\":\"phone\"}", 14));
    lg("test log line \"quoted\"");
    jbuf_t j; jb_init(&j);
    report_build(&j, "1.2.3", 10000, "{\"pid\":1}", 1);
    CHECK(json_valid(j.buf, j.len));
    CHECK(strstr(j.buf, "\"S1\":{\"status\":\"SKIP\",\"ms\":7,\"data\":{\"count\":4}}") != NULL);
    CHECK(strstr(j.buf, "\"BAD\":{\"status\":\"ERROR\",\"ms\":1,\"data\":null}") != NULL);
    CHECK(strstr(j.buf, "\"client\":{\"ps5\": {\"ua\":\"PlayStation 5\"},\"other\":{\"ua\":\"phone\"}}") != NULL);
    CHECK(strstr(j.buf, "\"schema\":1") && strstr(j.buf, "\"version\":\"1.2.3\"") && strstr(j.buf, "test log line"));
    jb_free(&j);
    jb_init(&j);
    report_build(&j, NULL, 1, NULL, 0);
    CHECK(json_valid(j.buf, j.len) && strstr(j.buf, "\"version\":null"));
    jb_free(&j);
    jb_init(&j);
    report_item_json(&j, "S6.create", 3, 15000, "{\"timeout_ms\":15000}");
    CHECK(!strcmp(j.buf, "{\"id\":\"S6.create\",\"status\":\"TIMEOUT\",\"ms\":15000,\"data\":{\"timeout_ms\":15000}}"));
    jb_free(&j);
    for (int i = 0; i < REPORT_MAX_ITEMS + 2; i++) { char id[8]; snprintf(id, sizeof id, "X%d", i); report_set(id, 0, 0, "1"); }
    CHECK(report_set("overflow", 0, 0, "1") == -1);
    report_reset();
}

static int fast_fn(jbuf_t *j, void *a) { (void)a; jb_puts(j, "{\"fast\":true}"); return 0; }
static int slow_fn(jbuf_t *j, void *a) { (void)a; usleep(600 * 1000); jb_puts(j, "{\"slow\":true}"); return 1; }
static void t_task(void) {
    jbuf_t o; jb_init(&o); int rc = -1;
    CHECK(task_run_timeout(fast_fn, NULL, 1000, &o, &rc) == 0 && rc == 0 && !strcmp(o.buf, "{\"fast\":true}"));
    jb_free(&o); jb_init(&o);
    CHECK(task_run_timeout(slow_fn, NULL, 100, &o, &rc) == 1 && o.len == 0);   /* abandoned */
    jb_free(&o);
    usleep(800 * 1000);   /* let the abandoned thread finish and free its state (ASan/valgrind clean) */
}

static void *srv_thread(void *a) { http_server_t *s = a; http_serve(s); close(s->listen_fd); return NULL; }  /* like main() */

static int raw_req(int port, const char *req, char *out, size_t cap) {
    /* tiny raw client for requests net_http_req cannot make (bodies, bad headers) */
    int fd = -1;
    struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET; sa.sin_port = htons((unsigned short)port); sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa)) { close(fd); return -1; }
    http_write_all(fd, req, strlen(req));
    size_t got = 0; ssize_t n;
    while (got + 1 < cap && (n = recv(fd, out + got, cap - 1 - got, 0)) > 0) got += (size_t)n;
    out[got] = 0; close(fd);
    const char *b; return net_http_split(out, got, &b);
}

static void *par_client(void *a) {
    int *p = a; char b[64];
    *p = net_http_req("GET", *p, "/", NULL, 3000, b, sizeof b);
    return NULL;
}

static void t_server(void) {
    int port = 0, took = 0;
    int base = 18000 + (int)(getpid() % 1000) * 10;
    int fd = instance_acquire(base, 9, &port, &took);
    CHECK(fd >= 0 && port == base && !took);
    http_server_t s = { fd, port, R, 5, &g_srv_quit, NULL, 0, 0 };
    pthread_t th; pthread_create(&th, NULL, srv_thread, &s);
    char body[256], raw[2048];
    CHECK(net_http_req("GET", port, "/", NULL, 2000, body, sizeof body) == 200 && !strcmp(body, "{\"ok\":1}"));
    CHECK(net_http_req("GET", port, "/missing", NULL, 2000, body, sizeof body) == 404 && strstr(body, "not_found"));
    CHECK(net_http_req("GET", port, "/echo", NULL, 2000, body, sizeof body) == 405);
    CHECK(net_http_req("POST", port, "/echo", NULL, 2000, body, sizeof body) == 403);         /* CSRF */
    CHECK(raw_req(port, "POST /echo HTTP/1.1\r\nHost: x\r\nX-PS5Dash-Request: 1\r\nContent-Length: 5\r\n\r\nhello", raw, sizeof raw) == 200
          && strstr(raw, "\r\n\r\nhello"));
    CHECK(raw_req(port, "POST /echo HTTP/1.1\r\nHost: h:1\r\nOrigin: http://h:1\r\nContent-Length: 2\r\n\r\nok", raw, sizeof raw) == 200);
    CHECK(raw_req(port, "BAD\r\n\r\n", raw, sizeof raw) == 400);
    CHECK(raw_req(port, "POST /echo HTTP/1.1\r\nContent-Length: 70000\r\n\r\n", raw, sizeof raw) == 413);
    CHECK(net_http_req("GET", base - 1, "/", NULL, 500, body, sizeof body) == -1);              /* refused */
    /* 20 parallel clients */
    pthread_t cl[20]; int res[20];
    for (int i = 0; i < 20; i++) { res[i] = port; pthread_create(&cl[i], NULL, par_client, &res[i]); }
    int all = 1;
    for (int i = 0; i < 20; i++) { pthread_join(cl[i], NULL); if (res[i] != 200) all = 0; }
    CHECK(all);
    /* second instance: takes the port over (server above answers /api/v1/info with app ps5-dash-*) */
    int port2 = 0, fd2 = instance_acquire(base, 9, &port2, &took);
    CHECK(fd2 >= 0 && port2 == base && took == 1);
    pthread_join(th, NULL);
    /* a foreign (non-ps5-dash) holder -> fallback port */
    int port3 = 0, fd3 = instance_acquire(base, 9, &port3, &took);
    CHECK(fd3 >= 0 && port3 == base + 1 && !took);    /* fd2 is a bare listener: no reply -> treated as foreign */
    close(fd2); close(fd3);
}

static void t_log(void) {
    char dir[] = "/tmp/ps5dash-logXXXXXX", p[300], q[310];
    CHECK(mkdtemp(dir));
    snprintf(p, sizeof p, "%s/x.log", dir); snprintf(q, sizeof q, "%s.prev", p);
    FILE *f = fopen(p, "w"); fputs("old run\n", f); fclose(f);
    f = fopen(q, "w"); fputs("older run\n", f); fclose(f);
    snprintf(q, sizeof q, "%s.1", p); f = fopen(q, "w"); fclose(f);
    log_open(p);                                  /* old current -> .prev, the older .prev is gone */
    size_t n; char *prev = log_file_read(1, &n);
    CHECK(prev && !strcmp(prev, "old run\n")); free(prev);
    CHECK(access(q, F_OK) != 0);                  /* legacy .1 removed */
    for (int i = 0; i < 6000; i++) lg("line %05d ................................................................", i);
    struct stat st; CHECK(stat(p, &st) == 0 && st.st_size <= 520 * 1024);
    char *cur = log_file_read(0, &n);
    CHECK(cur && strstr(cur, "line 00000") && strstr(cur, "line 00199") && !strstr(cur, "line 00300"));
    CHECK(cur && strstr(cur, "line 05999") && strstr(cur, "older log dropped"));
    free(cur);
    for (int i = 0; i < 10; i++) lg_limited("k", 2, 3600, "flap %d", i);
    cur = log_file_read(0, &n);
    CHECK(cur && strstr(cur, "flap 1") && !strstr(cur, "flap 2")); free(cur);
    log_open(p);                                  /* next run: the file above becomes .prev */
    prev = log_file_read(1, &n); CHECK(prev && strstr(prev, "flap 1")); free(prev);
    cur = log_file_read(0, &n); CHECK(cur && n == 0); free(cur);
    log_open(NULL);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    t_json(); t_parse(); t_csrf(); t_router(); t_report(); t_task(); t_server(); t_log();
    printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "OK", g_n, g_fail);
    return g_fail != 0;
}
