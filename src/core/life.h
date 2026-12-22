/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Lifecycle of a tile's service around an action: launch -> "starting" -> online | failed, stop -> "stopping" ->
   offline. The phase lives in the tile's health entry (health.h); this module owns the thread that watches the process
   list, the stop jobs and the event history (log "lifecycle: ...", GET diag "lifecycle"). Thread-safe. */
#ifndef PS5DASH_LIFE_H
#define PS5DASH_LIFE_H
#include "json.h"
#include "pstop.h"

#define LIFE_EVENTS       32
#define LIFE_JOBS         4
#define LIFE_STOP_WAIT_MS 2500    /* POST stop answers with the result if it is ready by then, else 202 */

int life_start(volatile int *quit);
/* log line + history entry */
void life_event(const char *tile, const char *event, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void life_events_json(jbuf_t *j);

/* a launch task was accepted by Payload Manager's client */
void life_launch(const char *tile);
/* its result (pldmgr thread): code NULL = started */
void life_launch_result(const char *tile, const char *code, int elapsed_ms);

/* 1 while a stop job of this tile runs (a launch must wait) */
int life_stopping(const char *tile);
/* starts a stop job and waits up to wait_ms. 1 = finished (res filled), 0 = still running (its result goes out as SSE
   "task" {action: "stop"}), -1 = no job could be started or one is running already */
int life_stop(const char *tile, const char *pattern, int port, const char *path, int wait_ms, pstop_res_t *res);
#endif
