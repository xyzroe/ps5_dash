/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "log.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define RING 8192
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static FILE *g_file;
static char g_path[256];
#define LOG_MAX (512 * 1024)      /* hard cap of the current file */
#define LOG_HEAD_LINES 200        /* start of the run, kept when the file is cut */
#define LOG_KEEP_TAIL (256 * 1024)
static long g_size;
static int g_lines;

/* cuts the middle: first LOG_HEAD_LINES lines + a marker + the newest LOG_KEEP_TAIL bytes */
static void trim_locked(void) {
    fclose(g_file); g_file = NULL;
    FILE *f = fopen(g_path, "rb");
    char *buf = NULL; long n = 0;
    if (f) {
        fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
        buf = n > 0 ? malloc((size_t)n) : NULL;
        if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
        fclose(f);
    }
    if (!buf) { g_file = fopen(g_path, "w"); g_size = 0; g_lines = 0; return; }
    long he = 0; int ln = 0;
    while (he < n && ln < LOG_HEAD_LINES) { if (buf[he++] == '\n') ln++; }
    long ts = n - LOG_KEEP_TAIL;
    if (ts < he) ts = he;
    while (ts < n && buf[ts - 1] != '\n') ts++;
    char tmp[272]; snprintf(tmp, sizeof tmp, "%s.tmp", g_path);
    FILE *o = fopen(tmp, "wb");
    if (o) {
        fwrite(buf, 1, (size_t)he, o);
        fprintf(o, "[ ... %ld bytes of older log dropped (size limit) ... ]\n", ts - he);
        fwrite(buf + ts, 1, (size_t)(n - ts), o);
        fclose(o); rename(tmp, g_path);
    }
    free(buf);
    g_file = fopen(g_path, "a");
    g_size = g_file ? ftell(g_file) : 0;
}
static char g_ring[RING];
static size_t g_pos, g_fill;

void log_open(const char *path) {
    pthread_mutex_lock(&mu);
    if (g_file) fclose(g_file);
    snprintf(g_path, sizeof g_path, "%s", path ? path : "");
    g_file = NULL; g_size = 0; g_lines = 0;
    if (path) {
        /* one file per run + one previous run: <path> -> <path>.prev (the old .prev is replaced) */
        char a[272];
        snprintf(a, sizeof a, "%s.prev", path);
        rename(path, a);
        snprintf(a, sizeof a, "%s.1", path); unlink(a);     /* leftovers of the old 3 x 1 MB scheme */
        snprintf(a, sizeof a, "%s.2", path); unlink(a);
        g_file = fopen(path, "w");
    }
    pthread_mutex_unlock(&mu);
}

static void vlg(const char *fmt, va_list ap);
void lg(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vlg(fmt, ap); va_end(ap);
}

static void vlg(const char *fmt, va_list ap) {
    char line[512];
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int n = snprintf(line, sizeof line, "[%6ld.%03ld] ", (long)ts.tv_sec, ts.tv_nsec / 1000000);
    int m = vsnprintf(line + n, sizeof line - (size_t)n - 1, fmt, ap);
    size_t len = (size_t)n + (m < 0 ? 0 : ((size_t)m < sizeof line - (size_t)n - 1 ? (size_t)m : sizeof line - (size_t)n - 2));
    line[len++] = '\n'; line[len] = 0;
    pthread_mutex_lock(&mu);
    fputs(line, stderr);
    if (g_file) {
        fputs(line, g_file); fflush(g_file);
        g_size += (long)len; g_lines++;
        if (g_size > LOG_MAX) trim_locked();
    }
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

#define RL_KEYS 32
static struct { char key[48]; long start; int n, dropped; } g_rl[RL_KEYS];

void lg_limited(const char *key, int max, int window_s, const char *fmt, ...) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    long now = (long)ts.tv_sec;
    int emit = 1, dropped = 0, i, free_i = -1;
    pthread_mutex_lock(&mu);
    for (i = 0; i < RL_KEYS; i++) {
        if (!g_rl[i].key[0]) { if (free_i < 0) free_i = i; continue; }
        if (!strcmp(g_rl[i].key, key)) break;
    }
    if (i == RL_KEYS) {                         /* new key (table full: reuse the slot 0 = never blocks logging) */
        i = free_i >= 0 ? free_i : 0;
        snprintf(g_rl[i].key, sizeof g_rl[i].key, "%s", key);
        g_rl[i].start = now; g_rl[i].n = 0; g_rl[i].dropped = 0;
    }
    if (now - g_rl[i].start >= window_s) { dropped = g_rl[i].dropped; g_rl[i].start = now; g_rl[i].n = 0; g_rl[i].dropped = 0; }
    if (g_rl[i].n >= max) { g_rl[i].dropped++; emit = 0; } else g_rl[i].n++;
    pthread_mutex_unlock(&mu);
    if (dropped) lg("%s: %d similar lines suppressed in the last %d s", key, dropped, window_s);
    if (!emit) return;
    va_list ap; va_start(ap, fmt); vlg(fmt, ap); va_end(ap);
}

char *log_file_read(int prev, size_t *len) {
    char p[280];
    if (len) *len = 0;
    pthread_mutex_lock(&mu);
    if (!g_path[0]) { pthread_mutex_unlock(&mu); return NULL; }
    snprintf(p, sizeof p, "%s%s", g_path, prev ? ".prev" : "");
    FILE *f = fopen(p, "rb");
    char *buf = NULL;
    if (f) {
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        if (n >= 0 && (buf = malloc((size_t)n + 1))) {
            size_t r = fread(buf, 1, (size_t)n, f);
            buf[r] = 0; if (len) *len = r;
        }
        fclose(f);
    }
    pthread_mutex_unlock(&mu);
    return buf;
}
