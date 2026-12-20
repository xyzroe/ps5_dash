/* SPDX-License-Identifier: GPL-3.0-or-later */
/* REST API /api/v1 (contract: docs/API.md) + static fallback. Owns the in-memory config (mutex) and the list of
   notices shown in the UI (fallback port, config restored from .bak, save failures, dev mode ...). */
#ifndef PS5DASH_API_H
#define PS5DASH_API_H
#include "http.h"
#include <stddef.h>
#include <time.h>

typedef struct {
    const char *app, *version, *platform;
    int port, base_port, took_over;
    time_t start;
    volatile int *quit;
} api_ctx_t;

/* loads config (notices for recovery), syncs the registry; data_dir must exist */
void api_init(const api_ctx_t *ctx, const char *data_dir);
/* port from config.json (settings.port) to listen on; call after api_init */
int api_config_port(void);
/* after the listener is up */
void api_set_server(int port, int base_port, int took_over);
/* the reclaim thread moved the server back to the base port: update state, deeplink (shortcut) and clients */
void api_port_moved(int port);
/* visible in GET state "notices" and the UI banner (code is translated by the client) */
void api_notice(const char *code, const char *detail);
/* settings.background.value == value -> reset to the default background (media.c after DELETE) */
void api_background_removed(const char *value);

extern const http_route_t api_routes[];
extern const size_t api_nroutes;
/* M2: starts discovery (scanner thread) and the home-screen shortcut; call after api_set_server */
void api_m2_start(void);
/* main.c: closes the listening socket (POST /api/v1/shutdown calls it before quitting) */
void api_set_release_port(void (*fn)(void));
#endif
