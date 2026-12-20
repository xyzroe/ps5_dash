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
#include "core/platform.h"
#ifdef PS5DASH_PROBE
#include "probe/probe.h"
#define APP_NAME "ps5-dash-probe"
#else
#include "core/api.h"
#include "core/health.h"
#include "core/registry.h"
#include "core/sse.h"
#include "core/static.h"
#define APP_NAME "ps5-dash"
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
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

/* first non-loopback IPv4 address, "" if none yet */
static void local_ip(char *out, size_t cap) {
    struct ifaddrs *ifs = NULL;
    out[0] = 0;
    if (getifaddrs(&ifs)) return;
    for (struct ifaddrs *i = ifs; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
        struct in_addr a = ((struct sockaddr_in *)i->ifa_addr)->sin_addr;
        if ((ntohl(a.s_addr) >> 24) == 127) continue;
        inet_ntop(AF_INET, &a, out, (socklen_t)cap);
        break;
    }
    freeifaddrs(ifs);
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

int main(void) {
    signal(SIGPIPE, SIG_IGN);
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
    api_ctx_t ctx = { APP_NAME, PS5DASH_VERSION, plat_name(), 0, 0, 0, g_start, &g_quit };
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
    for (int attempt = 1; attempt <= 15 && fd < 0; attempt++) {
        fd = instance_acquire(base, PORT_SPAN, &g_port, &g_took_over);
        if (fd >= 0) break;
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
    local_ip(ip, sizeof ip);
    snprintf(msg, sizeof msg, "%s %s: http://%s:%d/%s%s", APP_NAME, PS5DASH_VERSION, ip[0] ? ip : "<console-ip>", g_port,
#ifdef PS5DASH_PROBE
             "probe",
#else
             "",
#endif
             g_port != g_base ? " (port busy, fallback)" : "");
    lg("listening: %s", msg);
    plat_notify(msg);

#ifdef PS5DASH_PROBE
    size_t ncore = sizeof core_routes / sizeof *core_routes, n = ncore + probe_nroutes;
    http_route_t *routes = malloc(sizeof *routes * n);
    if (!routes) return 1;
    memcpy(routes, core_routes, sizeof core_routes);
    probe_init(g_port, &g_quit, PS5DASH_VERSION);
    memcpy(routes + ncore, probe_routes, sizeof *routes * probe_nroutes);
    http_server_t s = { fd, g_port, routes, n, &g_quit, NULL };
#else
    api_set_server(g_port, g_base, g_took_over);
    if (health_start(&g_quit)) api_notice("health_failed", "health thread could not start");
    http_server_t s = { fd, g_port, api_routes, api_nroutes, &g_quit, NULL };
#endif
    http_serve(&s);
    close(fd);
#ifndef PS5DASH_PROBE
    sse_wake_all();
#endif
    lg("%s exiting", APP_NAME);
    sleep(1);   /* let in-flight responses (e.g. the shutdown reply) finish */
    return 0;
}
