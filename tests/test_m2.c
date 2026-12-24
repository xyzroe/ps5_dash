/* SPDX-License-Identifier: GPL-3.0-or-later */
/* M2 host tests: mini regex, signature matching, port scan + probe against fake services that listen on the
   interface address only (never loopback), the quiet "elfldr" target (fails the test if it receives a byte),
   timeouts, discovery merge, shortcut param.json and idempotency. */
#include "../src/core/discovery.h"
#include "../src/core/registry.h"
#include "../src/core/health.h"
#include "../src/core/jsonp.h"
#include "../src/core/log.h"
#include "../src/core/minire.h"
#include "../src/core/netif.h"
#include "../src/core/scan.h"
#include "../src/core/shortcut.h"
#include "../src/core/svcprobe.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---- fake services ---- */
enum { F_HTTP, F_FTP, F_TELNET, F_ELFLDR, F_BLACKHOLE };
typedef struct { int fd, port, type, got_bytes, conns; volatile int stop; pthread_t th; const char *reply; } fake_t;

static int listen_on(in_addr_t addr, int *port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_addr.s_addr = addr; a.sin_port = 0;
    if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 16)) { close(fd); return -1; }
    socklen_t l = sizeof a; getsockname(fd, (struct sockaddr *)&a, &l);
    *port = ntohs(a.sin_port);
    return fd;
}

static void *fake_run(void *arg) {
    fake_t *f = arg;
    while (!f->stop) {
        struct pollfd pf = { f->fd, POLLIN, 0 };
        if (poll(&pf, 1, 100) <= 0) continue;
        int c = accept(f->fd, NULL, NULL);
        if (c < 0) continue;
        f->conns++;
        char buf[2048];
        if (f->type == F_FTP) { const char *b = "220 fake ftpd ready\r\n"; send(c, b, strlen(b), 0); }
        if (f->type == F_TELNET) { const char b[] = "\xff\xfb\x01login: "; send(c, b, sizeof b - 1, 0); }
        struct pollfd cp = { c, POLLIN, 0 };
        int wait = f->type == F_BLACKHOLE ? 3000 : 700;
        if (poll(&cp, 1, wait) > 0) {
            ssize_t n = recv(c, buf, sizeof buf - 1, 0);
            if (n > 0) {
                f->got_bytes += (int)n;
                if (f->type == F_HTTP) send(c, f->reply, strlen(f->reply), 0);
                if (f->type == F_BLACKHOLE) usleep(1500000);   /* read the request, never answer */
            }
        }
        close(c);
    }
    return NULL;
}

static int fake_start(fake_t *f, int type, in_addr_t addr, const char *reply) {
    memset(f, 0, sizeof *f);
    f->type = type; f->reply = reply;
    f->fd = listen_on(addr, &f->port);
    if (f->fd < 0) return -1;
    pthread_create(&f->th, NULL, fake_run, f);
    return 0;
}
static void fake_stop(fake_t *f) { f->stop = 1; pthread_join(f->th, NULL); close(f->fd); }

static const char *HTTP_TR = "HTTP/1.1 409 Conflict\r\nServer: Transmission\r\nX-Transmission-Session-Id: abc\r\n"
                             "Content-Type: text/html\r\n\r\n<html><head><title>409: Conflict</title></head></html>";
static const char *HTTP_PLAIN = "HTTP/1.0 200 OK\r\nServer: tinyweb/1.0\r\nContent-Type: text/html\r\n\r\n"
                                "<html><head><title>  My   Tool </title></head><body>hello</body></html>";

static void t_minire(void) {
    CHECK(mre_match("^220", "220 ready", 9));
    CHECK(!mre_match("^220", " 220", 4));
    CHECK(mre_match(".+", "x", 1) && !mre_match(".+", "", 0));
    CHECK(mre_match("^transmission", "Transmission-daemon", 19));       /* case-insensitive */
    CHECK(mre_match("ftp\\d+$", "myftp42", 7) && !mre_match("ftp\\d+$", "myftp42x", 8));
    CHECK(mre_match("v[0-9]+\\.[0-9]+", "ver v1.25", 9));
    CHECK(mre_match("a[^b]c", "axc", 3) && !mre_match("a[^b]c", "abc", 3));
    CHECK(mre_match("colou?r", "color", 5) && mre_match("colou?r", "colour", 6));
    CHECK(mre_match(NULL, "x", 1) && mre_match("", "", 0));
    CHECK(mre_match("x*$", "", 0));
}

static const char *SIGS =
  "{\"schema_version\":1,\"signatures\":["
  "{\"id\":\"tr\",\"name\":{\"en\":\"Transmission\"},\"kind\":\"http\",\"quiet\":false,\"url\":\"http://{host}:%d/transmission/web/\","
  " \"ports\":[{\"port\":%d,\"proto\":\"tcp\"}],\"match\":{\"process\":\"^transmission\",\"http\":{\"path\":\"/\",\"status\":409,"
  " \"headers\":{\"X-Transmission-Session-Id\":\".+\"},\"strong\":true},\"banner\":null}},"
  "{\"id\":\"weak\",\"name\":{\"en\":\"Weak\"},\"kind\":\"http\",\"quiet\":false,\"url\":\"http://{host}:%d/\","
  " \"ports\":[{\"port\":%d,\"proto\":\"tcp\"}],\"match\":{\"http\":{\"path\":\"/\",\"status\":null,\"strong\":false}}},"
  "{\"id\":\"ftp\",\"name\":{\"en\":\"FTP\"},\"kind\":\"ftp\",\"quiet\":false,\"url\":\"ftp://{host}:%d/\","
  " \"ports\":[{\"port\":%d,\"proto\":\"tcp\"}],\"match\":{\"http\":null,\"banner\":\"^220\"}},"
  "{\"id\":\"elfldr\",\"name\":{\"en\":\"elfldr\"},\"kind\":\"tcp\",\"quiet\":true,\"url\":\"\","
  " \"ports\":[{\"port\":%d,\"proto\":\"tcp\"}],\"match\":{}},"
  "{\"id\":\"titled\",\"name\":{\"en\":\"Titled\"},\"kind\":\"http\",\"quiet\":false,\"url\":\"\","
  " \"ports\":[{\"port\":1}],\"match\":{\"http\":{\"path\":\"/\",\"title\":\"^my tool$\",\"server\":\"tinyweb\"}}}"
  "]}";

static jnode_t *g_root;
static const jnode_t *load_sigs(int tr, int weak, int ftp, int elf) {
    static char buf[4096];
    snprintf(buf, sizeof buf, SIGS, tr, tr, weak, weak, ftp, ftp, elf);
    jp_free(g_root);
    g_root = jp_parse(buf, strlen(buf), NULL, 0);
    return jp_get(g_root, "signatures");
}

static void fake_res(probe_res_t *r, int port, int kind, int status, const char *hdrs, const char *title, const char *banner) {
    memset(r, 0, sizeof *r);
    r->port = port; r->kind = kind; r->status = status;
    snprintf(r->path, sizeof r->path, "/");
    snprintf(r->headers, sizeof r->headers, "%s", hdrs ? hdrs : "");
    probe_header(r, "Server", r->server, sizeof r->server);
    snprintf(r->title, sizeof r->title, "%s", title ? title : "");
    snprintf(r->banner, sizeof r->banner, "%s", banner ? banner : "");
}

static void t_match(void) {
    const jnode_t *s = load_sigs(9091, 5940, 2121, 9021);
    CHECK(s && s->count == 5);
    probe_res_t r; int sc = 0;
    fake_res(&r, 9091, PR_HTTP, 409, "X-Transmission-Session-Id: abc\r\nServer: x\r\n", "", NULL);
    const jnode_t *m = probe_match(s, &r, NULL, 0, &sc);
    CHECK(m && !strcmp(jp_str(m, "id", ""), "tr") && sc >= 3);
    const char *procs[] = { "init", "transmission-da" };
    probe_match(s, &r, procs, 2, &sc); CHECK(sc >= 4);                       /* process adds one */
    r.port = 7777; m = probe_match(s, &r, NULL, 0, &sc);                     /* strong: other port still ok */
    CHECK(m && !strcmp(jp_str(m, "id", ""), "tr"));
    fake_res(&r, 9091, PR_HTTP, 200, "", "", NULL);                          /* explicit status contradicts */
    m = probe_match(s, &r, NULL, 0, &sc); CHECK(!m);
    fake_res(&r, 5940, PR_HTTP, 200, "", "x", NULL);                         /* weak: port + sane reply = 2 */
    CHECK(!probe_match(s, &r, NULL, 0, &sc));                                /* the port alone proves nothing */
    m = probe_match_level(s, &r, NULL, 0, PM_MAYBE, &sc); CHECK(m && !strcmp(jp_str(m, "id", ""), "weak") && sc == 2);
    r.port = 5941; CHECK(!probe_match(s, &r, NULL, 0, &sc));                 /* weak elsewhere: 1 = unknown */
    fake_res(&r, 5940, PR_HTTP, 503, "", "", NULL); CHECK(!probe_match(s, &r, NULL, 0, &sc));
    fake_res(&r, 2121, PR_BANNER, 0, NULL, NULL, "220 hi"); m = probe_match(s, &r, NULL, 0, &sc);
    CHECK(m && !strcmp(jp_str(m, "id", ""), "ftp"));
    fake_res(&r, 2121, PR_BANNER, 0, NULL, NULL, "SSH-2.0"); CHECK(!probe_match(s, &r, NULL, 0, &sc));
    fake_res(&r, 2121, PR_HTTP, 200, "", "", NULL); CHECK(!probe_match(s, &r, NULL, 0, &sc));   /* banner sig, HTTP reply */
    fake_res(&r, 5940, PR_BANNER, 0, NULL, NULL, "220 x"); CHECK(!probe_match(s, &r, NULL, 0, &sc)); /* http sig, banner */
    fake_res(&r, 9021, PR_TCP, 0, NULL, NULL, NULL); m = probe_match(s, &r, NULL, 0, &sc);
    CHECK(m && !strcmp(jp_str(m, "id", ""), "elfldr"));
    fake_res(&r, 4444, PR_HTTP, 200, "Server: tinyweb/1.0\r\n", "My Tool", NULL);    /* title + server, any port */
    m = probe_match(s, &r, NULL, 0, &sc); CHECK(m && !strcmp(jp_str(m, "id", ""), "titled"));
    fake_res(&r, 4444, PR_HTTP, 200, "Server: tinyweb/1.0\r\n", "Other", NULL); CHECK(!probe_match(s, &r, NULL, 0, &sc));
    /* tie between two weak signatures on one port -> unknown */
    const char *two = "{\"schema_version\":1,\"signatures\":[{\"id\":\"a\",\"kind\":\"http\",\"ports\":[{\"port\":8080}],\"match\":{\"http\":{\"path\":\"/\"}}},"
                      "{\"id\":\"b\",\"kind\":\"http\",\"ports\":[{\"port\":8080}],\"match\":{\"http\":{\"path\":\"/\"}}}]}";
    jnode_t *t2 = jp_parse(two, strlen(two), NULL, 0);
    fake_res(&r, 8080, PR_HTTP, 200, "", "", NULL);
    CHECK(!probe_match(jp_get(t2, "signatures"), &r, NULL, 0, &sc));
    jp_free(t2);
    CHECK(probe_port_is_quiet(9020) && probe_port_is_quiet(9021) && probe_port_is_quiet(3232) && !probe_port_is_quiet(9091));
    CHECK(probe_sig_quiet_port(s, 9021) && !probe_sig_quiet_port(s, 9091));
    const char *paths[4]; CHECK(probe_paths_for_port(s, 9091, paths, 4) == 1 && !strcmp(paths[0], "/"));
}

/* ---- RECOG4: the services of the owner's console against the embedded signatures ---- */
extern const unsigned char g_signatures_json[];
extern const unsigned int g_signatures_json_len;
static const char *m_id(const jnode_t *sigs, const probe_res_t *r, const char *const *procs, int np, int level) {
    const jnode_t *m = probe_match_level(sigs, r, procs, np, level, NULL);
    return m ? jp_str(m, "id", "") : "";
}
static void t_known_services(void) {
    jnode_t *d = jp_parse((const char *)g_signatures_json, g_signatures_json_len, NULL, 0);
    const jnode_t *s = jp_get(d, "signatures");
    CHECK(s && s->count > 101);
    static const struct { int port, status; const char *hdrs, *title, *proc, *want; } T[] = {
        /* title from the sources (docs/signatures-sources.md), no process */
        { 8097, 200, "Content-Type: text/html; charset=utf-8\r\n", "Kraken Mount v1.9.0", NULL, "kraken-mount" },
        { 8097, 200, "", "", "kraken-mount.elf", "kraken-mount" },
        { 10101, 200, "", "ShadowMount+ Library", NULL, "shadowmountplus" },
        { 10101, 404, "", "", "shadowmountplus.elf", "shadowmountplus" },
        { 9092, 200, "", "Transmission for PS5: settings", NULL, "transmission" },   /* child port, never asked for 409 */
        { 9092, 200, "", "", "Transmission.elf", "transmission" },
        { 9093, 200, "", "Transmission for PS5: settings", NULL, "transmission" },   /* 9092 busy: next free port */
        { 1986, 200, "", "Leonida Enhanced", NULL, "leonida-ee" },
        { 9797, 200, "", "Home Screen Manager", NULL, "home-screen-manager" },
        { 8888, 200, "", "PS5 Web File Manager", NULL, "ps5-web-file-manager" },
        { 8888, 200, "", "zftpd", NULL, "zftpd" },
        { 9050, 200, "", "LiveShell Engine", NULL, "liveshell" },
        { 6767, 200, "", "HearBridge", NULL, "hearbridge" },
        { 9295, 403, "", "", "SceRemotePlay", "ps5-remote-play" },
    };
    for (size_t i = 0; i < sizeof T / sizeof *T; i++) {
        probe_res_t r; fake_res(&r, T[i].port, PR_HTTP, T[i].status, T[i].hdrs, T[i].title, NULL);
        const char *procs[] = { "SceShellUI", T[i].proc ? T[i].proc : "payload.elf" };
        const char *got = m_id(s, &r, procs, 2, PM_KNOWN);
        if (strcmp(got, T[i].want)) printf("  :%d '%s' proc=%s -> '%s', want %s\n", T[i].port, T[i].title, T[i].proc ? T[i].proc : "-", got, T[i].want);
        CHECK(!strcmp(got, T[i].want));
    }
    probe_res_t r;
    fake_res(&r, 8097, PR_HTTP, 200, "", "Some other page", NULL);          /* right port, foreign title */
    CHECK(!m_id(s, &r, NULL, 0, PM_KNOWN)[0] && strcmp(m_id(s, &r, NULL, 0, PM_MAYBE), "kraken-mount"));
    fake_res(&r, 8097, PR_HTTP, 200, "", "", NULL);                        /* right port, no evidence */
    CHECK(!m_id(s, &r, NULL, 0, PM_KNOWN)[0] && !strcmp(m_id(s, &r, NULL, 0, PM_MAYBE), "kraken-mount"));
    fake_res(&r, 2121, PR_BANNER, 0, NULL, NULL, "220-Welcome to ftpsrv.elf running on pid 90");
    CHECK(!strcmp(m_id(s, &r, NULL, 0, PM_KNOWN), "ftpsrv"));
    int low = 0, quiet_http = 0;
    for (const jnode_t *x = s ? s->child : NULL; x; x = x->next) {
        const jnode_t *m = jp_get(x, "match"), *ts = jp_get(m, "titles");
        low += !strcmp(jp_str(x, "confidence", ""), "low");
        quiet_http += jp_bool(x, "quiet", 0) && ts;
        /* a signature never recognises a bare reply on its port (quiet ports excepted) */
        fake_res(&r, (int)jp_num(jp_at(jp_get(x, "ports"), 0), "port", 0), PR_HTTP, 200, "", "", NULL);
        int ok = 0; probe_score(x, &r, NULL, 0, &ok);
        CHECK(jp_bool(x, "quiet", 0) || ok != PM_KNOWN);
        /* every title pattern matches its own beginning */
        for (const jnode_t *t = ts ? ts->child : NULL; t; t = t->next) CHECK(t->t == JN_STR && t->s[0] == '^' && t->slen >= 5);
    }
    CHECK(low > 0 && !quiet_http);
    jp_free(d);
}

static void t_autoname(void) {
    static const struct { int kind, status; const char *hdrs, *title, *banner, *body, *want; } T[] = {
        { PR_HTTP, 200, "", "My Tool", NULL, NULL, "My Tool" },
        { PR_HTTP, 404, "Server: tinyweb/1.0\r\n", "404 Not Found", NULL, NULL, "tinyweb/1.0" },
        { PR_HTTP, 401, "WWW-Authenticate: Basic realm=\"NAS box\"\r\n", "", NULL, NULL, "NAS box" },
        { PR_HTTP, 200, "X-App-Name: Fancy\r\nServer: x/1\r\n", "", NULL, NULL, "Fancy" },
        { PR_HTTP, 200, "", "", NULL, "{\"name\":\"ps5-thing\",\"version\":\"1.2\"}", "ps5-thing 1.2" },
        { PR_HTTP, 200, "", "", NULL, "# HELP ps5_soc_temp Temperature\n", "Prometheus metrics (ps5_soc_temp)" },
        { PR_HTTP, 200, "Content-Type: text/plain\r\n", "", NULL, "ps5-exporter 1.4\n\nGET /metrics", "ps5-exporter 1.4" },
        { PR_HTTP, 403, "", "", NULL, NULL, "" },
        { PR_BANNER, 0, NULL, NULL, "220 (vsFTPd 3.0)", NULL, "FTP: (vsFTPd 3.0)" },
        { PR_BANNER, 0, NULL, NULL, "SSH-2.0-dropbear", NULL, "SSH: 2.0-dropbear" },
        { PR_TCP, 0, NULL, NULL, NULL, NULL, "" },
    };
    for (size_t i = 0; i < sizeof T / sizeof *T; i++) {
        probe_res_t r; char nm[128];
        fake_res(&r, 1234, T[i].kind, T[i].status, T[i].hdrs, T[i].title, T[i].banner);
        probe_header(&r, "WWW-Authenticate", r.auth, sizeof r.auth);
        char body[256] = ""; if (T[i].body) { snprintf(body, sizeof body, "%s", T[i].body); r.body = body; r.blen = strlen(body); }
        probe_autoname(&r, nm, sizeof nm);
        if (strcmp(nm, T[i].want)) printf("  autoname %zu: '%s' want '%s'\n", i, nm, T[i].want);
        CHECK(!strcmp(nm, T[i].want));
    }
}

/* recog5: Kraken Mount gzips "/" (no title): recognised by /kraken.appcache; Transmission's ports are two processes;
   every port resolves to its own name / process / pm_id; hand-made tiles with a placeholder name take the signature's */
static void t_recog5(void) {
    jnode_t *d = jp_parse((const char *)g_signatures_json, g_signatures_json_len, NULL, 0);
    const jnode_t *s = jp_get(d, "signatures");
    probe_res_t r; char body[] = "CACHE MANIFEST\n# 1.9.0 0123456789abcdef\nCACHE:\n/\n";
    fake_res(&r, 8097, PR_HTTP, 200, "Content-Type: text/cache-manifest\r\n", "", NULL);
    snprintf(r.path, sizeof r.path, "/kraken.appcache"); r.body = body; r.blen = strlen(body);
    CHECK(!strcmp(m_id(s, &r, NULL, 0, PM_KNOWN), "kraken-mount"));
    char nf[] = "Not found"; r.body = nf; r.blen = strlen(nf); r.status = 404;
    CHECK(strcmp(m_id(s, &r, NULL, 0, PM_KNOWN), "kraken-mount"));   /* another server on 8097 */
    fake_res(&r, 8097, PR_HTTP, 200, "Content-Encoding: gzip\r\n", "", NULL);   /* the gzip page alone: only a guess */
    CHECK(!m_id(s, &r, NULL, 0, PM_KNOWN)[0]);
    const char *paths[6]; int np = probe_paths_for_port(s, 8097, paths, 6), has = 0;
    for (int i = 0; i < np; i++) has |= !strcmp(paths[i], "/kraken.appcache");
    CHECK(has);
    /* the manager process alone does not prove the daemon's port */
    fake_res(&r, 9091, PR_HTTP, 200, "", "", NULL);
    const char *mgr[] = { "Transmission.elf" }, *dmn[] = { "transmission_d.elf" };
    CHECK(strcmp(m_id(s, &r, mgr, 1, PM_KNOWN), "transmission"));
    CHECK(!strcmp(m_id(s, &r, dmn, 1, PM_KNOWN), "transmission"));
    fake_res(&r, 9092, PR_HTTP, 200, "", "", NULL);
    CHECK(!strcmp(m_id(s, &r, mgr, 1, PM_KNOWN), "transmission"));
    CHECK(registry_load_signatures((const char *)g_signatures_json, g_signatures_json_len) > 101);
    char pat[96];
    CHECK(registry_sig_process("transmission", 9091, pat, sizeof pat) && !strcmp(pat, "^transmission_d"));
    CHECK(registry_sig_process("transmission", 9092, pat, sizeof pat) && !strcmp(pat, "^transmission\\.elf"));
    CHECK(registry_sig_process("transmission", 0, pat, sizeof pat) && !strcmp(pat, "^transmission"));
    CHECK(registry_sig_process("kraken-mount", 8097, pat, sizeof pat) && !strcmp(pat, "^kraken-mount"));
    CHECK(registry_id_port("sig:transmission:9092") == 9092 && registry_id_port("sig:transmission") == 0 && registry_id_port("man:u1") == 0);
    cfg_tile_t t, o; memset(&t, 0, sizeof t);
    snprintf(t.id, sizeof t.id, "sig:transmission:9092"); snprintf(t.sig, sizeof t.sig, "transmission");
    registry_resolve(&t, &o);
    CHECK(o.check_port == 9092 && !strcmp(o.check_path, "/") && !strcmp(o.pm_id, "transmission-ps5") &&
          strstr(o.name, "Transmission") && strstr(o.name, "Settings") && !strcmp(o.url, "http://{host}:9092/"));
    snprintf(t.id, sizeof t.id, "sig:transmission");
    registry_resolve(&t, &o);
    CHECK(o.check_port == 9091 && !strcmp(o.check_path, "/transmission/rpc") && !strcmp(o.name, "{\"en\":\"Transmission\"}"));
    memset(&t, 0, sizeof t);                                   /* man:u2 on 8097 once recognised */
    snprintf(t.id, sizeof t.id, "man:u2"); snprintf(t.sig, sizeof t.sig, "kraken-mount");
    t.check_type = CHECK_HTTP; t.check_port = 8097;
    registry_resolve(&t, &o);
    CHECK(!strcmp(o.pm_id, "kraken-mount") && !strcmp(o.icon, "kraken-mount") && strstr(o.name, "Kraken Mount"));
    CHECK(disc_placeholder_name("", 8097, NULL));
    CHECK(disc_placeholder_name("{\"en\":\"Service :8097\"}", 8097, NULL));
    CHECK(disc_placeholder_name("{\"en\":\"Service :9092\",\"ru\":\"\xd0\xa1\xd0\xb5\xd1\x80\xd0\xb2\xd0\xb8\xd1\x81 :9092\"}", 9092, NULL));
    CHECK(disc_placeholder_name("{\"en\":\"Maybe Kraken Mount (:8097)\"}", 8097, NULL));
    CHECK(disc_placeholder_name("{\"en\":\"thing 7\"}", 8097, "thing 7"));
    CHECK(!disc_placeholder_name("{\"en\":\"Service :8097\"}", 9092, NULL));
    CHECK(!disc_placeholder_name("{\"en\":\"My mounts\"}", 8097, NULL));
    CHECK(!disc_placeholder_name("{\"en\":\"Service :8097\",\"ru\":\"Mine\"}", 8097, NULL));
    { const char *e = "{\"schema_version\":1,\"signatures\":[]}"; registry_load_signatures(e, strlen(e)); }
    jp_free(d);
}

/* parent + child port = two tiles (recog5: one per port, "sig:<id>:<port>" for the child); a nameless service
   is asked for /api etc. once; LiveShell's stop port is never connected to */
static void t_child_net(void) {
    char ip[48];
    if (!netif_ip(ip, sizeof ip)) return;
    in_addr_t a = netif_addr();
    fake_t pa, ch, anon;
    CHECK(!fake_start(&pa, F_HTTP, a, HTTP_TR));
    CHECK(!fake_start(&ch, F_HTTP, a, "HTTP/1.0 200 OK\r\n\r\n<title>Transmission for PS5: settings</title>"));
    CHECK(!fake_start(&anon, F_HTTP, a, "HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n{\"app\":\"thing\",\"version\":\"7\"}"));
    char buf[1024];
    snprintf(buf, sizeof buf, "{\"signatures\":[{\"id\":\"tr\",\"name\":{\"en\":\"Transmission\"},\"kind\":\"http\",\"url\":\"http://{host}:%d/\","
        "\"ports\":[{\"port\":%d},{\"port\":%d,\"path\":\"/s\",\"name\":{\"en\":\"Settings\"}}],\"match\":{\"titles\":[\"^Transmission for PS5\"],"
        "\"http\":{\"path\":\"/\",\"status\":409,\"headers\":{\"X-Transmission-Session-Id\":\".+\"},\"strong\":true}}}]}", pa.port, pa.port, ch.port);
    jnode_t *d = jp_parse(buf, strlen(buf), NULL, 0);
    char dir[] = "/tmp/ps5dash-m2-cXXXXXX"; CHECK(mkdtemp(dir) != NULL);
    disc_init(dir, jp_get(d, "signatures"));
    cfg_t *c = calloc(1, sizeof *c); cfg_defaults(c);
    c->s.extra_ports[0] = anon.port; c->s.extra_ports[1] = 9049; c->s.nextra = 2;
    disc_set_user(c, 10000);
    static cfg_tile_t t[DISC_MAX]; static disc_meta_t m[DISC_MAX];
    CHECK(disc_scan_now(0) == 3);
    int n = disc_tiles(c, t, m, DISC_MAX), k = -1;
    CHECK(n == 3);                                           /* recog5: one tile per port, no links */
    for (int i = 0; i < n; i++) if (!strcmp(t[i].id, "sig:tr")) k = i;
    CHECK(k >= 0 && m[k].port == pa.port && !t[k].url[0]);
    char want[64]; snprintf(want, sizeof want, "http://{host}:%d/s", ch.port);
    char cid[40]; snprintf(cid, sizeof cid, "sig:tr:%d", ch.port);
    CHECK(disc_get(c, cid, &t[0], &m[0]) && m[0].port == ch.port && t[0].check_port == ch.port && !strcmp(t[0].url, want));
    char un[16]; snprintf(un, sizeof un, "unk:%d", anon.port);
    CHECK(disc_get(c, un, &t[0], &m[0]) && !strcmp(m[0].title, "thing 7") && strstr(t[0].name, "thing 7"));
    int conns = anon.conns;
    disc_scan_now(0); usleep(200000);
    CHECK(anon.conns - conns <= 2);                          /* connect scan + "/": no second round of /api ... */
    fake_stop(&pa);
    disc_scan_now(0);
    CHECK(disc_get(c, cid, &t[0], &m[0]) && m[0].present && m[0].port == ch.port && !strcmp(t[0].url, want));
    CHECK(!disc_get(c, "sig:tr", &t[0], &m[0]) || !m[0].present);
    CHECK(probe_port_is_never(9049) && !probe_port_is_never(9050));
    probe_res_t r; CHECK(probe_port(9049, 0, "/", 300, &r) == PR_CLOSED); probe_free(&r);
    fake_stop(&ch); fake_stop(&anon); free(c); disc_init(dir, NULL); jp_free(d);
}

static void t_shortcut(void) {
    char root[] = "/tmp/ps5dash-m2-scXXXXXX";
    CHECK(mkdtemp(root) != NULL);
    char pj[600];
    int n = shortcut_param_json(pj, sizeof pj, "192.168.1.50", 10000);
    jnode_t *o = jp_parse(pj, (size_t)n, NULL, 0);
    CHECK(o && !strcmp(jp_str(o, "titleId", ""), "DASH10000") && jp_num(o, "applicationCategoryType", 0) == 65536);
    CHECK(o && !strcmp(jp_str(o, "deeplinkUri", ""), "http://192.168.1.50:10000/"));
    CHECK(o && !strcmp(jp_str(jp_get(jp_get(o, "localizedParameters"), "en-US"), "titleName", ""), "PS5 Dash"));
    CHECK(!strstr(pj, "127.0.0.1"));
    jp_free(o);
    extern int plat_host_appinst_calls;
    char err[160];
    int c0 = plat_host_appinst_calls;
    CHECK(!shortcut_present(root));
    CHECK(shortcut_sync(root, "192.168.1.50", 10000, 0, err, sizeof err) == SC_INSTALLED && plat_host_appinst_calls == c0 + 1);
    CHECK(shortcut_present(root));
    CHECK(shortcut_sync(root, "192.168.1.50", 10000, 0, err, sizeof err) == SC_UNCHANGED && plat_host_appinst_calls == c0 + 1);
    CHECK(shortcut_sync(root, "192.168.1.50", 10003, 0, err, sizeof err) == SC_INSTALLED && plat_host_appinst_calls == c0 + 2);
    char path[300], buf[600];
    snprintf(path, sizeof path, "%s/DASH10000/sce_sys/param.json", root);
    FILE *f = fopen(path, "r"); size_t k = f ? fread(buf, 1, sizeof buf - 1, f) : 0; if (f) fclose(f); buf[k] = 0;
    CHECK(strstr(buf, "http://192.168.1.50:10003/") != NULL);
    CHECK(shortcut_sync(root, "10.0.0.7", 10003, 0, err, sizeof err) == SC_INSTALLED);       /* IP change */
    CHECK(shortcut_sync(root, "10.0.0.7", 10003, 1, err, sizeof err) == SC_INSTALLED);       /* force */
    snprintf(path, sizeof path, "%s/DASH10000/sce_sys/icon0.png", root);
    struct stat st; CHECK(!stat(path, &st) && st.st_size > 100);
    setenv("PS5DASH_APPINST_FAIL", "1", 1);
    CHECK(shortcut_sync(root, "10.0.0.8", 10003, 0, err, sizeof err) == SC_FAILED && strstr(err, "simulated"));
    CHECK(!shortcut_present(root));                         /* no marker after a failed registration */
    unsetenv("PS5DASH_APPINST_FAIL");
    CHECK(shortcut_sync(root, "10.0.0.8", 10003, 0, err, sizeof err) == SC_INSTALLED);
    CHECK(shortcut_remove(root, err, sizeof err) == SC_REMOVED && !shortcut_present(root));
}

static int has(const int *v, int n, int x) { for (int i = 0; i < n; i++) if (v[i] == x) return 1; return 0; }

/* config entries of found services: what is stored is laid over what the scanner sees */
static void t_overlay(cfg_t *c, int titled_port, int unk_port) {
    cfg_tile_t raw, out; disc_meta_t m;
    memset(&raw, 0, sizeof raw);
    /* recognised on a port its signature does not list: an entry without an address follows the found port */
    strcpy(raw.id, "sig:titled"); strcpy(raw.sig, "titled"); strcpy(raw.name, "{\"en\":\"Mine\"}");
    CHECK(disc_overlay(&raw, &out, &m) == 1 && out.check_port == titled_port && out.check_type == CHECK_HTTP &&
          strstr(out.url, "http://{host}:") && !strcmp(out.name, "{\"en\":\"Mine\"}") && !raw.url[0]);
    /* checks switched off by the user stay off */
    raw.check_type = CHECK_NONE; raw.check_port = titled_port;
    CHECK(disc_overlay(&raw, &out, &m) == 1 && out.check_type == CHECK_NONE);
    /* an unknown port keeps its id; its name comes only from the reply (recog4: banner/title), nothing is stored */
    memset(&raw, 0, sizeof raw);
    snprintf(raw.id, sizeof raw.id, "unk:%d", unk_port); raw.hidden = 1;
    CHECK(disc_overlay(&raw, &out, &m) == 1 && m.unknown && !raw.name[0] && out.check_port == unk_port && out.hidden);
    /* edited unk:<port> that is recognised now: gets the signature, keeps the edit */
    snprintf(raw.id, sizeof raw.id, "unk:%d", titled_port); raw.hidden = 0; strcpy(raw.name, "{\"en\":\"Mine\"}");
    CHECK(disc_overlay(&raw, &out, &m) == 1 && !strcmp(out.sig, "titled") && !m.unknown && !strcmp(out.name, raw.name));
    c->tiles[0] = raw; c->ntiles = 1;
    CHECK(!disc_get(c, "sig:titled", &out, &m));            /* no second tile for the same port */
    /* only a place is stored: the recognised tile takes over, nothing is shown without the service */
    raw.name[0] = 0; raw.order = 3; c->tiles[0] = raw;
    CHECK(disc_overlay(&raw, &out, &m) == -1 && disc_get(c, "sig:titled", &out, &m));
    strcpy(raw.id, "sig:nothere"); strcpy(raw.sig, "nothere");
    CHECK(disc_overlay(&raw, &out, &m) == -1);
    raw.hidden = 1; CHECK(disc_overlay(&raw, &out, &m) == 0 && out.hidden);      /* the hidden list keeps it */
    /* a tile added by hand on a recognised port gets the signature (icon, launch, stop); other hosts do not */
    memset(&raw, 0, sizeof raw);
    strcpy(raw.id, "man:u1"); strcpy(raw.url, "http://{host}:1/"); raw.check_type = CHECK_HTTP; raw.check_port = titled_port;
    CHECK(disc_overlay(&raw, &out, &m) == 0 && !strcmp(out.sig, "titled"));
    strcpy(raw.url, "http://10.0.0.9:1/"); CHECK(disc_overlay(&raw, &out, &m) == 0 && !out.sig[0]);
    c->ntiles = 0;
}

static void t_net(void) {
    char ip[48];
    if (!netif_ip(ip, sizeof ip)) { printf("SKIP network tests: no non-loopback IPv4 interface\n"); return; }
    in_addr_t a = netif_addr();
    fake_t tr, plain, ftp, tel, elf, hole, lo;
    CHECK(!fake_start(&tr, F_HTTP, a, HTTP_TR));
    CHECK(!fake_start(&plain, F_HTTP, a, HTTP_PLAIN));
    CHECK(!fake_start(&ftp, F_FTP, a, NULL));
    CHECK(!fake_start(&tel, F_TELNET, a, NULL));
    CHECK(!fake_start(&elf, F_ELFLDR, a, NULL));
    probe_watch_port = elf.port;
    CHECK(!fake_start(&hole, F_BLACKHOLE, a, NULL));
    CHECK(!fake_start(&lo, F_HTTP, htonl(INADDR_LOOPBACK), HTTP_PLAIN));   /* loopback-only: must stay invisible */
    int closed_fd, closed; closed_fd = listen_on(a, &closed); close(closed_fd);
    /* level B */
    int ports[] = { tr.port, plain.port, ftp.port, tel.port, elf.port, hole.port, lo.port, closed }, open_p[16];
    long long t0 = health_now_ms();
    int nf = scan_ports(ports, 8, SCAN_QUICK_CONC, SCAN_TIMEOUT_MS, open_p, 16, NULL, NULL, NULL, 0, 0);
    CHECK(nf == 6 && has(open_p, 6, tr.port) && has(open_p, 6, elf.port) && !has(open_p, 6, lo.port) && !has(open_p, 6, closed));
    CHECK(health_now_ms() - t0 < 1000);
    usleep(200000);
    CHECK(probe_watch_sends == 0); if (elf.got_bytes) printf("note: %d foreign bytes on the elf fake (another scanner)\n", elf.got_bytes);
    /* level C */
    probe_res_t r;
    CHECK(probe_port(plain.port, 0, "/", PROBE_TIMEOUT_MS, &r) == PR_HTTP && r.status == 200 && !strcmp(r.title, "My Tool") && strstr(r.server, "tinyweb"));
    probe_free(&r);
    CHECK(probe_port(ftp.port, 0, "/", PROBE_TIMEOUT_MS, &r) == PR_BANNER && !strncmp(r.banner, "220 fake", 8)); probe_free(&r);
    CHECK(probe_port(tel.port, 0, "/", PROBE_TIMEOUT_MS, &r) == PR_BANNER && strstr(r.banner, "login")); probe_free(&r);
    usleep(800000);
    CHECK(ftp.got_bytes == 0 && tel.got_bytes == 0);       /* banner services: nothing was sent */
    CHECK(probe_port(elf.port, 1, "/", PROBE_TIMEOUT_MS, &r) == PR_TCP); probe_free(&r);
    t0 = health_now_ms();
    CHECK(probe_port(hole.port, 0, "/", 800, &r) == PR_TCP); probe_free(&r);
    long long el = health_now_ms() - t0;
    if (!(el >= 700 && el < 1300)) printf("hole el=%lld\n", el);
    CHECK(el >= 700 && el < 1300);                          /* timeout honoured */
    CHECK(probe_port(lo.port, 0, "/", 500, &r) == PR_CLOSED); probe_free(&r);
    CHECK(probe_port(closed, 0, "/", 500, &r) == PR_CLOSED); probe_free(&r);
    /* discovery: quick scan with signatures on the fake ports */
    const jnode_t *s = load_sigs(tr.port, 1, ftp.port, elf.port);
    char dir[] = "/tmp/ps5dash-m2-dXXXXXX"; CHECK(mkdtemp(dir) != NULL);
    disc_init(dir, s);
    cfg_t *c = calloc(1, sizeof *c); cfg_defaults(c);
    c->s.extra_ports[0] = plain.port; c->s.extra_ports[1] = tel.port; c->s.extra_ports[2] = lo.port; c->s.nextra = 3;
    disc_set_user(c, 10000);
    CHECK(disc_scan_now(0) == 5);
    usleep(300000);
    CHECK(probe_watch_sends == 0); if (elf.got_bytes) printf("note: %d foreign bytes on the elf fake (another scanner)\n", elf.got_bytes);
    static cfg_tile_t t[DISC_MAX]; static disc_meta_t m[DISC_MAX];
    int n = disc_tiles(c, t, m, DISC_MAX), seen = 0;
    char unk_tel[16]; snprintf(unk_tel, sizeof unk_tel, "unk:%d", tel.port);
    for (int i = 0; i < n; i++) {
        if (!strcmp(t[i].id, "sig:tr") && t[i].check_port == tr.port && t[i].check_type == CHECK_HTTP && m[i].is_new) seen |= 1;
        if (!strcmp(t[i].id, "sig:ftp") && t[i].check_type == CHECK_HTTP) seen |= 2;   /* banner service: http check, alive = online */
        if (!strcmp(t[i].id, "sig:elfldr")) seen |= 4;
        /* the plain service is recognised by title + server although its port is not in the signature */
        if (!strcmp(t[i].id, "sig:titled") && m[i].port == plain.port && !strcmp(m[i].title, "My Tool") && strstr(t[i].url, "http://{host}:")) seen |= 8;
        if (!strcmp(t[i].id, unk_tel) && !t[i].hidden && m[i].unknown && !t[i].url[0]) seen |= 16;
        CHECK(m[i].port != lo.port);
    }
    if (n != 5 || seen != 31) { printf("n=%d seen=%d\n", n, seen); for (int i = 0; i < n; i++) printf("  %s port=%d hidden=%d url=%s title=%s new=%d ct=%d\n", t[i].id, m[i].port, t[i].hidden, t[i].url, m[i].title, m[i].is_new, t[i].check_type); }
    CHECK(n == 5 && seen == 31);
    /* found services come out by port, not in discovery order (fake ports are random) */
    for (int i = 1; i < n; i++) CHECK(m[i - 1].port < m[i].port);
    for (int i = 0; i < n; i++) CHECK(t[i].order == 1000 + m[i].port);
    /* a config tile with the signature covers the found one */
    snprintf(c->tiles[0].id, sizeof c->tiles[0].id, "sig:tr"); snprintf(c->tiles[0].sig, sizeof c->tiles[0].sig, "tr"); c->ntiles = 1;
    CHECK(disc_tiles(c, t, m, DISC_MAX) == 4);
    c->ntiles = 0;
    t_overlay(c, plain.port, tel.port);
    char sp[300]; snprintf(sp, sizeof sp, "%s/state.json", dir);
    struct stat st; CHECK(!stat(sp, &st) && st.st_size > 20);
    /* service goes away: present = 0, still listed (not 24 h yet) */
    fake_stop(&ftp);
    CHECK(disc_scan_now(0) == 4);
    n = disc_tiles(c, t, m, DISC_MAX);
    int ftp_gone = 0;
    for (int i = 0; i < n; i++) if (!strcmp(t[i].id, "sig:ftp") && !m[i].present && !m[i].inactive) ftp_gone = 1;
    CHECK(ftp_gone);
    /* reload from state.json */
    disc_init(dir, s);
    n = disc_tiles(c, t, m, DISC_MAX);
    CHECK(n == 5);
    for (int i = 0; i < n; i++) CHECK(!m[i].is_new);
    /* full scan finds the plain service without extra_ports and recognises it by title + server */
    c->s.nextra = 0; disc_set_user(c, 10000);
    fake_t fresh;   /* a service no list knows: only the full scan can find it */
    CHECK(!fake_start(&fresh, F_HTTP, a, "HTTP/1.0 200 OK\r\n\r\n<title>Fresh</title>"));
    t0 = health_now_ms();
    int nfull = disc_scan_now(1);
    el = health_now_ms() - t0;
    printf("full scan: %d open, %lld ms\n", nfull, el);
    CHECK(nfull >= 4 && el < 120000);
    usleep(300000);
    CHECK(probe_watch_sends == 0); if (elf.got_bytes) printf("note: %d foreign bytes on the elf fake (another scanner)\n", elf.got_bytes);
    CHECK(disc_get(c, "sig:titled", &t[0], &m[0]) && m[0].port == plain.port && strstr(t[0].url, "http://{host}:"));
    char fr_id[16]; snprintf(fr_id, sizeof fr_id, "unk:%d", fresh.port);
    CHECK(disc_get(c, fr_id, &t[0], &m[0]) && m[0].is_new && !strcmp(m[0].title, "Fresh"));
    fake_stop(&fresh);
    char lo_id[16]; snprintf(lo_id, sizeof lo_id, "unk:%d", lo.port);
    CHECK(!disc_get(c, lo_id, &t[0], &m[0]));
    /* fix3: another ps5-dash copy (X-PS5Dash header) is "self", never unknown */
    fake_t other;
    CHECK(!fake_start(&other, F_HTTP, a, "HTTP/1.0 200 OK\r\nX-PS5Dash: 1\r\nContent-Type: text/html\r\n\r\n<title>ps5-dash</title>"));
    fake_t other2;   /* a second copy must not hide the first one */
    CHECK(!fake_start(&other2, F_HTTP, a, "HTTP/1.0 200 OK\r\nX-PS5Dash: 1\r\n\r\n<title>ps5-dash</title>"));
    c->s.extra_ports[0] = other.port; c->s.extra_ports[1] = other2.port; c->s.nextra = 2; disc_set_user(c, 10000);
    disc_scan_now(0);
    char self_id[20]; snprintf(self_id, sizeof self_id, "self:%d", other2.port);
    CHECK(disc_get(c, self_id, &t[0], &m[0]) && m[0].self);
    fake_stop(&other2);
    snprintf(self_id, sizeof self_id, "self:%d", other.port);
    CHECK(disc_get(c, self_id, &t[0], &m[0]) && m[0].self && !m[0].unknown && !t[0].hidden && strstr(t[0].name, "other copy"));
    char unk_o[20]; snprintf(unk_o, sizeof unk_o, "unk:%d", other.port);
    CHECK(!disc_get(c, unk_o, &t[0], &m[0]));
    fake_stop(&other);
    CHECK(disc_ignored_port(10003, PR_TCP, "") && disc_ignored_port(51413, PR_TCP, "") && disc_ignored_port(41800, PR_BANNER, ""));
    CHECK(!disc_ignored_port(10003, PR_HTTP, "") && !disc_ignored_port(10003, PR_TCP, "x") && !disc_ignored_port(9050, PR_TCP, ""));
    free(c);
    fake_stop(&tr); fake_stop(&plain); fake_stop(&tel); fake_stop(&elf); fake_stop(&hole); fake_stop(&lo);
}

/* process names from the S1 list on a real PS5 12.60 (docs/probe-12.60.json) against the embedded signatures */
static void t_proc_names_1260(void) {
    static const char *const ps[] = { "payload.elf", "web-file-mgr.elf", "transmission_d.elf", "leonida-webui",
        "kraken-mount.elf", "Transmission.elf", "HomeScreenManager", "kstuff.elf", "pldmgr.elf", "elfldr.elf", "SceShellUI" };
    static const struct { const char *id, *proc; } want[] = { { "transmission", "Transmission.elf" },
        { "transmission", "transmission_d.elf" }, { "leonida-ee", "leonida-webui" }, { "home-screen-manager", "HomeScreenManager" },
        { "pldmgr", "pldmgr.elf" }, { "ps5-web-file-manager", "web-file-mgr.elf" }, { "elfldr", "elfldr.elf" }, { "kraken-mount", "kraken-mount.elf" } };
    jnode_t *d = jp_parse((const char *)g_signatures_json, g_signatures_json_len, NULL, 0);
    const jnode_t *sigs = jp_get(d, "signatures");
    CHECK(sigs != NULL);
    for (size_t w = 0; w < sizeof want / sizeof *want; w++) {
        const char *pat = NULL;
        for (const jnode_t *x = sigs ? sigs->child : NULL; x; x = x->next)
            if (!strcmp(jp_str(x, "id", ""), want[w].id)) pat = jp_str(jp_get(x, "match"), "process", NULL);
        CHECK(pat && mre_match(pat, want[w].proc, strlen(want[w].proc)));
        int hits = 0;   /* each pattern names its own service only */
        for (size_t i = 0; pat && i < sizeof ps / sizeof *ps; i++) hits += mre_match(pat, ps[i], strlen(ps[i]));
        CHECK(hits == (!strcmp(want[w].id, "transmission") ? 2 : 1));
    }
    jp_free(d);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    log_open(NULL);
    t_minire();
    t_match();
    t_proc_names_1260();
    t_known_services();
    t_autoname();
    t_recog5();
    t_child_net();
    t_shortcut();
    t_net();
    printf("test_m2: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
