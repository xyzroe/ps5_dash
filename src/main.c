/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ps5-dash entry point. M0: single instance on port 10000 (fallback 10001-10009), hello page, /api/v1/info,
   /api/v1/shutdown (used by a newer copy to take the port over). Built with -DPS5DASH_PROBE it also serves /probe. */
#include "core/http.h"
#include "core/instance.h"
#include "core/json.h"
#include "core/log.h"
#include "core/platform.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef PS5DASH_PROBE
#include "probe/probe.h"
#define APP_NAME "ps5-dash-probe"
#else
#define APP_NAME "ps5-dash"
#endif
#ifndef PS5DASH_VERSION
#define PS5DASH_VERSION "0.0.0-dev"
#endif
#define BASE_PORT 10000
#define PORT_SPAN 9

extern const unsigned char g_hello_html[];
extern const unsigned int g_hello_html_len;

static volatile int g_quit;
static int g_port, g_took_over, g_base = BASE_PORT;
static time_t g_start;

static void h_root(http_conn_t *c, const http_req_t *r) {
    (void)r;
    http_send(c->fd, 200, "text/html; charset=utf-8", NULL, g_hello_html, g_hello_html_len);
}

static void h_info(http_conn_t *c, const http_req_t *r) {
    (void)r;
    jbuf_t j; jb_init(&j);
    jb_obj_begin(&j);
    jb_kv_str(&j, "app", APP_NAME);
    jb_kv_str(&j, "version", PS5DASH_VERSION);
    jb_kv_str(&j, "platform", plat_name());
    jb_kv_int(&j, "port", g_port);
    jb_kv_bool(&j, "fallback_port", g_port != g_base);
    jb_kv_bool(&j, "took_over", g_took_over);
    jb_kv_int(&j, "uptime", (long long)(time(NULL) - g_start));
#ifdef PS5DASH_PROBE
    jb_kv_bool(&j, "probe", 1);
#else
    jb_kv_bool(&j, "probe", 0);
#endif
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
    { "GET",  "/",                 h_root },
    { "GET",  "/index.html",       h_root },
    { "GET",  "/api/v1/info",      h_info },
    { "POST", "/api/v1/shutdown",  h_shutdown },
};

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    g_start = time(NULL);
    char path[192];
    mkdir(plat_data_dir(), 0755);
    snprintf(path, sizeof path, "%s/log", plat_data_dir()); mkdir(path, 0755);
    snprintf(path, sizeof path, "%s/log/%s.log", plat_data_dir(), APP_NAME);
    log_open(path);
    lg("%s %s starting (%s)", APP_NAME, PS5DASH_VERSION, plat_name());

    int base = BASE_PORT;
    const char *env = getenv("PS5DASH_PORT");   /* host tests only; unset on the console */
    if (env && atoi(env) > 0 && atoi(env) < 65500) base = atoi(env);
    int fd = instance_acquire(base, PORT_SPAN, &g_port, &g_took_over);
    g_base = base;
    if (fd < 0) {
        lg("no free port in %d-%d, exiting", BASE_PORT, BASE_PORT + PORT_SPAN);
        plat_notify(APP_NAME ": no free port 10000-10009");
        return 1;
    }
    char msg[128];
    snprintf(msg, sizeof msg, "%s %s: http://<ip>:%d/%s%s", APP_NAME, PS5DASH_VERSION, g_port,
#ifdef PS5DASH_PROBE
             "probe",
#else
             "",
#endif
             g_port != g_base ? " (port 10000 busy)" : "");
    plat_notify(msg);

    size_t n = sizeof core_routes / sizeof *core_routes;
#ifdef PS5DASH_PROBE
    probe_init(g_port, &g_quit, PS5DASH_VERSION);
    n += probe_nroutes;
#endif
    http_route_t *routes = malloc(sizeof *routes * n);
    if (!routes) return 1;
    memcpy(routes, core_routes, sizeof core_routes);
#ifdef PS5DASH_PROBE
    memcpy(routes + sizeof core_routes / sizeof *core_routes, probe_routes, sizeof *routes * probe_nroutes);
#endif
    http_server_t s = { fd, g_port, routes, n, &g_quit, NULL };
    http_serve(&s);
    close(fd);
    lg("%s exiting", APP_NAME);
    sleep(1);   /* let in-flight responses (e.g. the shutdown reply) finish */
    return 0;
}
