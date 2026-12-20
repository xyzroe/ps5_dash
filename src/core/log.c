/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "log.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define RING 8192
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static FILE *g_file;
static char g_path[256];
#define LOG_MAX (1024 * 1024)     /* ps5-dash.log, .1, .2: 1 MB x 3 */

static void rotate_locked(void) {
    char a[272], b[272];
    fclose(g_file); g_file = NULL;
    snprintf(a, sizeof a, "%s.1", g_path); snprintf(b, sizeof b, "%s.2", g_path);
    rename(a, b); rename(g_path, a);
    g_file = fopen(g_path, "a");
}
static char g_ring[RING];
static size_t g_pos, g_fill;

void log_open(const char *path) {
    pthread_mutex_lock(&mu);
    if (g_file) fclose(g_file);
    g_file = path ? fopen(path, "a") : NULL;
    snprintf(g_path, sizeof g_path, "%s", path ? path : "");
    pthread_mutex_unlock(&mu);
}

void lg(const char *fmt, ...) {
    char line[512];
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int n = snprintf(line, sizeof line, "[%6ld.%03ld] ", (long)ts.tv_sec, ts.tv_nsec / 1000000);
    va_list ap; va_start(ap, fmt);
    int m = vsnprintf(line + n, sizeof line - (size_t)n - 1, fmt, ap);
    va_end(ap);
    size_t len = (size_t)n + (m < 0 ? 0 : ((size_t)m < sizeof line - (size_t)n - 1 ? (size_t)m : sizeof line - (size_t)n - 2));
    line[len++] = '\n'; line[len] = 0;
    pthread_mutex_lock(&mu);
    fputs(line, stderr);
    if (g_file) { fputs(line, g_file); fflush(g_file); if (ftell(g_file) > LOG_MAX) rotate_locked(); }
    for (size_t i = 0; i < len; i++) { g_ring[g_pos] = line[i]; g_pos = (g_pos + 1) % RING; }
    g_fill = g_fill + len > RING ? RING : g_fill + len;
    pthread_mutex_unlock(&mu);
}

size_t log_tail(char *out, size_t cap) {
    if (!cap) return 0;
    pthread_mutex_lock(&mu);
    size_t start = (g_pos + RING - g_fill) % RING, n = g_fill < cap - 1 ? g_fill : cap - 1;
    start = (start + (g_fill - n)) % RING;
    for (size_t i = 0; i < n; i++) out[i] = g_ring[(start + i) % RING];
    pthread_mutex_unlock(&mu);
    out[n] = 0;
    return n;
}
