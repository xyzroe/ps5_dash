/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sse.h"
#include "http.h"
#include "log.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static char *g_ring[SSE_RING];
static unsigned long g_seq;     /* seq of the newest event; ring slot = seq % SSE_RING */
static int g_clients;
static char *g_topic_msg;          /* latest event of the only topic (SSE_HW) */
static unsigned long g_topic_seq;
static int g_topic_clients;

static char *frame(const char *event, const char *data) {
    size_t n = strlen(event) + strlen(data) + 24;
    char *m = malloc(n);
    if (m) snprintf(m, n, "event: %s\ndata: %s\n\n", event, data);
    return m;
}
void sse_publish_topic(int topic, const char *event, const char *data) {
    (void)topic;
    char *m = frame(event, data);
    if (!m) return;
    pthread_mutex_lock(&mu);
    free(g_topic_msg); g_topic_msg = m; g_topic_seq++;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
}
int sse_clients_topic(int topic) { (void)topic; pthread_mutex_lock(&mu); int c = g_topic_clients; pthread_mutex_unlock(&mu); return c; }
static int send_full(int fd, char *(*full)(void)) {
    char *d = full ? full() : NULL, *m = d ? frame("hw", d) : NULL;
    int ok = !m || !http_write_all(fd, m, strlen(m));
    free(d); free(m); return ok;
}

void sse_publish(const char *event, const char *data) {
    char *m = frame(event, data);
    if (!m) return;
    pthread_mutex_lock(&mu);
    g_seq++;
    free(g_ring[g_seq % SSE_RING]);
    g_ring[g_seq % SSE_RING] = m;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
}

int sse_clients(void) { pthread_mutex_lock(&mu); int c = g_clients; pthread_mutex_unlock(&mu); return c; }
void sse_wake_all(void) { pthread_mutex_lock(&mu); pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu); }

int sse_serve(int fd, volatile int *quit, const char *hello_event, const char *hello_data) {
    return sse_serve_topics(fd, quit, hello_event, hello_data, 0, NULL);
}
int sse_serve_topics(int fd, volatile int *quit, const char *hello_event, const char *hello_data, int topics, char *(*full)(void)) {
    pthread_mutex_lock(&mu);
    if (g_clients >= SSE_MAX_CLIENTS) { pthread_mutex_unlock(&mu); return -1; }
    g_clients++;
    unsigned long seen = g_seq, tseen = g_topic_seq;
    if (topics) g_topic_clients++;
    pthread_mutex_unlock(&mu);

    static const char hdr[] = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-cache\r\n"
                              "X-PS5Dash: 1\r\nConnection: keep-alive\r\nX-Accel-Buffering: no\r\n\r\nretry: 3000\n\n";
    int ok = !http_write_all(fd, hdr, sizeof hdr - 1);
    if (ok && hello_event) {
        char *m = malloc(strlen(hello_data) + strlen(hello_event) + 24);
        if (m) { sprintf(m, "event: %s\ndata: %s\n\n", hello_event, hello_data); ok = !http_write_all(fd, m, strlen(m)); free(m); }
    }
    if (ok && topics) ok = send_full(fd, full);
    time_t last = time(NULL);
    while (ok && !*quit) {
        char *batch[SSE_RING], *tm = NULL; int nb = 0, resync = 0, gap = 0;
        pthread_mutex_lock(&mu);
        if (g_seq == seen && (!topics || g_topic_seq == tseen)) {
            struct timeval now; gettimeofday(&now, NULL);
            struct timespec until = { now.tv_sec + 1, (long)now.tv_usec * 1000 };
            pthread_cond_timedwait(&cv, &mu, &until);
        }
        if (g_seq - seen > SSE_RING) { resync = 1; seen = g_seq; }
        while (seen < g_seq) { seen++; batch[nb] = g_ring[seen % SSE_RING] ? strdup(g_ring[seen % SSE_RING]) : NULL; nb++; }
        if (topics && g_topic_seq != tseen) {
            gap = g_topic_seq - tseen > 1; tseen = g_topic_seq;
            if (!gap) tm = strdup(g_topic_msg);
        }
        pthread_mutex_unlock(&mu);
        if (gap) ok = send_full(fd, full);
        else if (tm) ok = !http_write_all(fd, tm, strlen(tm));
        if (ok && resync) ok = !http_write_all(fd, "event: resync\ndata: {}\n\n", 24);
        for (int i = 0; i < nb; i++) {
            if (ok && batch[i]) ok = !http_write_all(fd, batch[i], strlen(batch[i]));
            free(batch[i]);
        }
        int sent = tm != NULL; free(tm);
        struct pollfd pf = { fd, POLLIN, 0 };          /* client closed the stream? (recv returns 0) */
        if (ok && poll(&pf, 1, 0) == 1) { char c; if (recv(fd, &c, 1, MSG_PEEK) <= 0) ok = 0; }
        if (nb || resync || sent || gap) last = time(NULL);
        else if (ok && time(NULL) - last >= 15) { ok = !http_write_all(fd, ": ping\n\n", 8); last = time(NULL); }
    }
    pthread_mutex_lock(&mu); g_clients--; if (topics) g_topic_clients--; pthread_mutex_unlock(&mu);
    return 0;
}
