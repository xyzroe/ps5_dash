/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "task.h"
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <time.h>

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int refs, done, rc;
    task_fn_t fn;
    void *arg;
    jbuf_t out;
} task_t;

static void task_unref(task_t *t) {
    pthread_mutex_lock(&t->mu);
    int last = --t->refs == 0;
    pthread_mutex_unlock(&t->mu);
    if (last) {
        jb_free(&t->out);
        pthread_cond_destroy(&t->cv);
        pthread_mutex_destroy(&t->mu);
        free(t);
    }
}

static void *task_thread(void *a) {
    task_t *t = a;
    jbuf_t j; jb_init(&j);
    int rc = t->fn(&j, t->arg);
    pthread_mutex_lock(&t->mu);
    t->out = j; t->rc = rc; t->done = 1;
    pthread_cond_signal(&t->cv);
    pthread_mutex_unlock(&t->mu);
    task_unref(t);
    return NULL;
}

int task_run_timeout(task_fn_t fn, void *arg, int ms, jbuf_t *out, int *rc) {
    task_t *t = calloc(1, sizeof *t);
    if (!t) return -1;
    pthread_mutex_init(&t->mu, NULL);
    pthread_cond_t cv0 = PTHREAD_COND_INITIALIZER;   /* pthread_cond_init is not in the verified import list */
    t->cv = cv0;
    t->refs = 2; t->fn = fn; t->arg = arg;
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 512 * 1024);
    if (pthread_create(&th, &at, task_thread, t)) {
        pthread_attr_destroy(&at);
        t->refs = 1; task_unref(t);
        return -1;
    }
    pthread_detach(th);   /* pthread_attr_setdetachstate is not in the verified import list */
    pthread_attr_destroy(&at);
    /* CLOCK_REALTIME for pthread_cond_timedwait (portable default) */
    struct timespec dl;
    clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += ms / 1000;
    dl.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (dl.tv_nsec >= 1000000000L) { dl.tv_sec++; dl.tv_nsec -= 1000000000L; }
    int res = 1;
    pthread_mutex_lock(&t->mu);
    while (!t->done) if (pthread_cond_timedwait(&t->cv, &t->mu, &dl) == ETIMEDOUT) break;
    if (t->done) {
        res = 0;
        if (rc) *rc = t->rc;
        jb_raw(out, t->out.buf ? t->out.buf : "null", t->out.buf ? t->out.len : 4);
    }
    pthread_mutex_unlock(&t->mu);
    task_unref(t);
    return res;
}
