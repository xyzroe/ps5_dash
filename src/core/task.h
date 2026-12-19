/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Run a risky call in its own thread and stop waiting after a timeout. A call that hangs is abandoned (its
   thread keeps its own copy of the state and frees it when it returns); the caller never blocks longer than ms. */
#ifndef PS5DASH_TASK_H
#define PS5DASH_TASK_H
#include "json.h"
/* fn writes one JSON value into j and returns 0 (PASS) or nonzero (FAIL) */
typedef int (*task_fn_t)(jbuf_t *j, void *arg);
/* returns 0 = finished (out holds fn's JSON, *rc its result), 1 = timed out, -1 = could not start.
   out must be jb_init()ed; arg must stay valid for the thread's lifetime (use static data). */
int task_run_timeout(task_fn_t fn, void *arg, int ms, jbuf_t *out, int *rc);
#endif
