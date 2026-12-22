/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ps5-dash entry point.
   ps5-dash.elf (M1): config, registry, health thread, REST API + SSE, embedded web UI; single instance on port
   settings.port (10000), fallback 10001-10009 with a notice in the UI. The start is always visible: a notification
   with the address, or with the reason it failed (like Leonida's web server v2), plus the log in /data/ps5-dash/log.
   Built with -DPS5DASH_PROBE: the M0 probe (hello page + /probe). */
#include "core/http.h"
#include "core/instance.h"
#include "core/json.h"
#include "core/log.h"
#include "core/netif.h"
#include "core/platform.h"
#ifdef PS5DASH_PROBE
#include "probe/probe.h"
#define APP_NAME "ps5-dash-probe"
#else
#include "core/api.h"
#include "core/health.h"
#include "core/hwstat.h"
#include "core/registry.h"
#include "core/sse.h"
#include "core/static.h"
#define APP_NAME "ps5-dash"
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifndef PS5DASH_VERSION
#define PS5DASH_VERSION "0.0.0-dev"
#endif
#define BASE_PORT 10000
#define PORT_SPAN 9

static volatile int g_quit;
static int g_port, g_took_over, g_base = BASE_PORT;
static time_t g_start;

/* The listening socket is released FIRST, before anything that can hang. 12.60: a copy that crashed (probe S7) or
   got stuck in exit() stays STOPPED (stat 4) with its sockets open; SIGKILL does not finish it, so the port stayed
   busy for every later copy. close() and _exit() are async-signal-safe. */
static http_server_t *volatile g_srv;
static volatile int g_listen_fd = -1;           /* before g_srv exists */
static int g_test_ignore_term;                  /* host tests: PS5DASH_TEST_IGNORE_TERM=1, deaf to SIGTERM and shutdown */
static volatile int g_deaf_quit __attribute__((unused));
static void release_port(void) {
    if (g_test_ignore_term) return;
    http_server_t *sv = g_srv;
    int fd = sv ? sv->listen_fd : g_listen_fd;
    if (fd >= 0) { shutdown(fd, SHUT_RDWR); close(fd); }
    if (sv) sv->listen_fd = -1; else g_listen_fd = -1;   /* never closed twice (the number may be reused) */
    if (sv) { int f1 = sv->swap_fd1; if (f1 > 0) close(f1 - 1); }   /* a reclaimed socket not yet picked up */
}
#ifdef PS5DASH_PROBE
extern const unsigned char g_hello_html[];
extern const unsigned int g_hello_html_len;
static void h_root(http_conn_t *c, const http_req_t *r) {
    (void)r;
    http_send(c->fd, 200, "text/html; charset=utf-8", NULL, g_hello_html, g_hello_html_len);
}
static void h_info(http_conn_t *c, const http_req_t *r) {
    (void)r;
    jbuf_t j; jb_init(&j);
    jb_obj_begin(&j);
    jb_kv_str(&j, "app", APP_NAME); jb_kv_str(&j, "version", PS5DASH_VERSION); jb_kv_str(&j, "platform", plat_name());
    jb_kv_int(&j, "port", g_port); jb_kv_bool(&j, "fallback_port", g_port != g_base); jb_kv_bool(&j, "took_over", g_took_over);
    jb_kv_int(&j, "uptime", (long long)(time(NULL) - g_start)); jb_kv_bool(&j, "probe", 1);
    jb_obj_end(&j);
    http_send_json(c->fd, 200, j.oom ? "{}" : j.buf);
    jb_free(&j);
}
static void h_shutdown(http_conn_t *c, const http_req_t *r) {
    (void)r;
    lg("shutdown requested (newer copy takes the port over)");
    http_send_json(c->fd, 202, "{\"ok\":true}");
    release_port();   /* the newer copy can bind right away, even if our exit hangs */
    g_quit = 1;
}
static const http_route_t core_routes[] = {
    { "GET", "/", h_root }, { "GET", "/index.html", h_root },
    { "GET", "/api/v1/info", h_info }, { "POST", "/api/v1/shutdown", h_shutdown },
};
#else
extern const unsigned char g_signatures_json[];
extern const unsigned int g_signatures_json_len;
#endif

/* reclaim thread: the base port became free, the server now listens there */
static void on_port_moved(int port) {
    g_port = port;
#ifndef PS5DASH_PROBE
    api_port_moved(port);
#endif
    char ip[64], m[160];
    int net = netif_ip(ip, sizeof ip);
    snprintf(m, sizeof m, "%s: moved to http://%s:%d/", APP_NAME, net ? ip : "<no network>", port);
    lg("%s", m);
    plat_notify(m);
}
static void on_term(int sig) {   /* a newer copy asks us to quit */
    (void)sig;
    if (g_test_ignore_term) return;
    release_port();
    g_quit = 1;
}
static void on_crash(int sig) {
    release_port();
#ifndef PS5DASH_PROBE
    hwstat_crash_note();
#endif
    _exit(128 + sig);
}
static void install_handlers(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sa.sa_handler = on_crash;
    sa.sa_flags = SA_RESETHAND;
    static const int crash[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGSYS };
    for (size_t i = 0; i < sizeof crash / sizeof *crash; i++) sigaction(crash[i], &sa, NULL);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    g_test_ignore_term = getenv("PS5DASH_TEST_IGNORE_TERM") != NULL;
    install_handlers();
    plat_set_process_name(APP_NAME ".elf");   /* elfldr names payloads "payload.elf"; peers are found by this name */
    g_start = time(NULL);
    char path[256];
    const char *dir = plat_data_dir();
    mkdir(dir, 0755);
    snprintf(path, sizeof path, "%s/log", dir); mkdir(path, 0755);
    snprintf(path, sizeof path, "%s/log/%s.log", dir, APP_NAME);
    log_open(path);
    lg("%s %s starting (%s)", APP_NAME, PS5DASH_VERSION, plat_name());

    int base = BASE_PORT;
#ifndef PS5DASH_PROBE
    registry_init();
    int nsig = registry_load_signatures((const char *)g_signatures_json, g_signatures_json_len);
    lg("registry: %d signatures", nsig);
    api_ctx_t ctx = { APP_NAME, PS5DASH_VERSION, plat_name(), 0, 0, 0, g_start, g_test_ignore_term ? &g_deaf_quit : &g_quit };
    api_init(&ctx, dir);
    base = api_config_port();
    snprintf(path, sizeof path, "%s/www", dir);
    static_set_dev_dir(path);
    if (static_dev_active()) api_notice("dev_mode", path);
    if (nsig < 0) api_notice("signatures_invalid", "embedded signatures.json could not be parsed");
#endif
    const char *env = getenv("PS5DASH_PORT");   /* host tests only; unset on the console */
    if (env && atoi(env) > 0 && atoi(env) < 65500) base = atoi(env);
    g_base = base;

    /* the port may be held by a closing copy or the network may not be up yet: retry, tell the user */
    int fd = -1, err = 0;
    instance_set_quit(&g_quit);
    for (int attempt = 1; attempt <= 15 && fd < 0; attempt++) {
        fd = instance_acquire(base, PORT_SPAN, &g_port, &g_took_over);
        if (g_quit) {   /* a newer copy started meanwhile: leave it the port */
            if (fd >= 0) close(fd);
            lg("%s: a newer copy took over during start, exiting", APP_NAME);
            _exit(0);
        }
        if (fd >= 0) { g_listen_fd = fd; break; }
        err = errno;
        lg("listen on %d-%d failed (errno %d), attempt %d", base, base + PORT_SPAN, err, attempt);
        if (attempt == 3) {
            char m[128]; snprintf(m, sizeof m, APP_NAME ": ports %d-%d busy (errno %d), still trying", base, base + PORT_SPAN, err);
            plat_notify(m);
        }
        sleep(2);
    }
    if (fd < 0) {
        char m[160];
        snprintf(m, sizeof m, APP_NAME " NOT started: no free port %d-%d (errno %d). Log: %s/log", base, base + PORT_SPAN, err, dir);
        lg("%s", m);
        plat_notify(m);
        return 1;
    }
    char ip[64], msg[192];
    int have_net = netif_ip(ip, sizeof ip);
    snprintf(msg, sizeof msg, "%s %s: http://%s:%d/%s%s", APP_NAME, PS5DASH_VERSION, have_net ? ip : "<no network>", g_port,
#ifdef PS5DASH_PROBE
             "probe",
#else
             "",
#endif
             g_port != g_base ? " (port busy, fallback)" : "");
    lg("listening: %s", msg);
    plat_notify(msg);
    if (g_port != g_base && instance_busy_reason()[0]) {
        char m2[200]; snprintf(m2, sizeof m2, "%s: port %d busy (old copy, e.g. payload.elf?) - restart the console to get %d back", APP_NAME, g_base, g_base);
        plat_notify(m2);
    }

#ifdef PS5DASH_PROBE
    size_t ncore = sizeof core_routes / sizeof *core_routes, n = ncore + probe_nroutes;
    http_route_t *routes = malloc(sizeof *routes * n);
    if (!routes) return 1;
    memcpy(routes, core_routes, sizeof core_routes);
    probe_init(g_port, &g_quit, PS5DASH_VERSION);
    memcpy(routes + ncore, probe_routes, sizeof *routes * probe_nroutes);
    http_server_t s = { fd, g_port, routes, n, &g_quit, NULL, 0, 0 };
#else
    api_set_server(g_port, g_base, g_took_over);
    api_set_release_port(release_port);
    if (health_start(&g_quit)) api_notice("health_failed", "health thread could not start");
    api_m2_start();   /* discovery thread + home-screen shortcut (own thread with a timeout) */
    http_server_t s = { fd, g_port, api_routes, api_nroutes, &g_quit, NULL, 0, 0 };
#endif
    g_srv = &s;
    if (g_port != g_base && instance_reclaim_start(g_base, &s, on_port_moved, &g_quit)) lg("instance: reclaim thread not started");
    http_serve(&s);
    g_srv = NULL; g_listen_fd = -1;
    if (s.listen_fd >= 0) { shutdown(s.listen_fd, SHUT_RDWR); close(s.listen_fd); }   /* port free before any cleanup */
#ifndef PS5DASH_PROBE
    sse_wake_all();
#endif
    lg("%s exiting", APP_NAME);
    sleep(1);   /* let in-flight responses (e.g. the shutdown reply) finish */
    if (getenv("PS5DASH_TEST_HANG_EXIT")) for (;;) sleep(1000);   /* host tests: exit that never ends */
    _exit(0);   /* no atexit/library teardown, no joins: worker threads may sit in system calls */
}
