/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "report.h"
#include "log.h"
#include "platform.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char id[16]; int status; long ms; char *data; } item_t;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static item_t g_items[REPORT_MAX_ITEMS];
static int g_n;
static char *g_client[2];

const char *report_status_name(int st) {
    static const char *const n[] = { "PASS", "FAIL", "SKIP", "TIMEOUT", "ERROR" };
    return st >= 0 && st <= 4 ? n[st] : "ERROR";
}

void report_reset(void) {
    pthread_mutex_lock(&mu);
    for (int i = 0; i < g_n; i++) free(g_items[i].data);
    memset(g_items, 0, sizeof g_items);
    g_n = 0;
    free(g_client[0]); free(g_client[1]); g_client[0] = g_client[1] = NULL;
    pthread_mutex_unlock(&mu);
}

int report_set(const char *id, int status, long ms, const char *data_json) {
    int valid = data_json && json_valid(data_json, strlen(data_json));
    char *d = strdup(valid ? data_json : "null");
    if (!d) return -1;
    if (!valid) status = REPORT_ERROR;
    pthread_mutex_lock(&mu);
    int i;
    for (i = 0; i < g_n && strcmp(g_items[i].id, id); i++) {}
    if (i == g_n) {
        if (g_n == REPORT_MAX_ITEMS) { pthread_mutex_unlock(&mu); free(d); return -1; }
        g_n++;
        snprintf(g_items[i].id, sizeof g_items[i].id, "%s", id);
    } else free(g_items[i].data);
    g_items[i].status = status; g_items[i].ms = ms; g_items[i].data = d;
    pthread_mutex_unlock(&mu);
    return 0;
}

int report_set_client(int slot, const char *json, size_t len) {
    if (slot < 0 || slot > 1) return -1;
    size_t s = 0;
    while (s < len && (json[s] == ' ' || json[s] == '\n' || json[s] == '\r' || json[s] == '\t')) s++;
    if (s == len || json[s] != '{' || !json_valid(json, len)) return -1;
    char *c = malloc(len + 1);
    if (!c) return -1;
    memcpy(c, json, len); c[len] = 0;
    pthread_mutex_lock(&mu);
    free(g_client[slot]); g_client[slot] = c;
    pthread_mutex_unlock(&mu);
    return 0;
}

void report_item_json(jbuf_t *j, const char *id, int status, long ms, const char *data_json) {
    jb_obj_begin(j);
    jb_kv_str(j, "id", id);
    jb_kv_str(j, "status", report_status_name(status));
    jb_kv_int(j, "ms", ms);
    jb_kv_raw(j, "data", data_json);
    jb_obj_end(j);
}

void report_build(jbuf_t *j, const char *version, int port, const char *sysinfo_json, int with_log) {
    jb_obj_begin(j);
    jb_kv_int(j, "schema", REPORT_SCHEMA);
    jb_kv_str(j, "app", "ps5-dash-probe");
    jb_kv_str(j, "version", version);
    jb_kv_str(j, "platform", plat_name());
    jb_kv_int(j, "port", port);
    jb_kv_raw(j, "sysinfo", sysinfo_json);
    jb_key(j, "items"); jb_obj_begin(j);
    pthread_mutex_lock(&mu);
    for (int i = 0; i < g_n; i++) {
        jb_key(j, g_items[i].id);
        jb_obj_begin(j);
        jb_kv_str(j, "status", report_status_name(g_items[i].status));
        jb_kv_int(j, "ms", g_items[i].ms);
        jb_kv_raw(j, "data", g_items[i].data);
        jb_obj_end(j);
    }
    jb_obj_end(j);
    jb_key(j, "client"); jb_obj_begin(j);
    jb_kv_raw(j, "ps5", g_client[0]);
    jb_kv_raw(j, "other", g_client[1]);
    jb_obj_end(j);
    pthread_mutex_unlock(&mu);
    if (with_log) {
        char *t = malloc(8192);
        if (t) { log_tail(t, 8192); jb_kv_str(j, "log", t); free(t); }
    }
    jb_obj_end(j);
}
