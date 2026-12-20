/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Payload Manager client (docs/PLAN.md §3.5, PM's PAYLOAD_API.md, API level 1). The browser cannot call PM (it
   rejects foreign Origin/Referer), so ps5-dash does it: UI -> POST /api/v1/tiles/{id}/{launch|update} -> here ->
   http://<console LAN IP>:8084/api/v1/... with X-PLDMGR-Request: 1 and no Origin.
   One background thread: GET info at start and every 10 min, GET status?id= for every pm_id of the config (cache,
   no refresh); refresh=1 only on POST pm/refresh. launch/update run as tasks in their own threads; progress and the
   result go out as SSE "task" events, cache changes as SSE "pldmgr" (the client reloads GET state). Thread-safe. */
#ifndef PS5DASH_PLDMGR_H
#define PS5DASH_PLDMGR_H
#include "json.h"
#include <stddef.h>

#define PM_PORT_DEFAULT 8084
#define PM_ID_MAX 48

/* the list of pm_ids to watch (api fills from the resolved tiles; called from the pldmgr thread) */
typedef int (*pldmgr_ids_fn)(char (*ids)[PM_ID_MAX], int max);
/* port: 0 = PM_PORT_DEFAULT (host tests: PS5DASH_PM_PORT). Starts the thread. 0 ok, -1 failed */
int pldmgr_start(volatile int *quit, pldmgr_ids_fn ids, int port);
/* the watched ids changed (config commit): fetch status of new ids soon */
void pldmgr_kick(void);
/* called (outside pldmgr locks) whenever the cache changed; api bumps the state rev */
void pldmgr_on_change(void (*cb)(void));

/* state.pldmgr object */
void pldmgr_state_json(jbuf_t *j);
/* tile part: writes the value of "pm" (object or null) and decides the buttons.
   launch: installed && !online && API usable; update: some slot update_available && updatable && API usable. */
void pldmgr_tile_json(jbuf_t *j, const char *pm_id, int online, int *launch, int *update);

/* POST tiles/{id}/{launch|update}: checks the cache and starts a task. Returns the HTTP status:
   202 (task_id filled), 503 (PM unavailable / API off / too old), 409 (not installed, running, busy, nothing to update,
   ambiguous slot), 400 (bad slot). *err = error code for {"error":{"code"}} when != 202. */
int pldmgr_action(const char *tile_id, const char *pm_id, int online, const char *action, const char *slot,
                  char *task_id, size_t cap, const char **err);
/* POST pm/refresh: info + status?refresh=1 for every id, in the background. 202, or 409 if one is running */
int pldmgr_refresh(void);

/* ---- pure helpers (unit tests) ---- */
typedef struct {
    char slot[96], kind[8], installed_version[32], latest_version[32], reason[24];
    int update_available, updatable, stale;
} pm_slot_t;
#define PM_MAX_SLOTS 4
typedef struct {
    char id[PM_ID_MAX];
    int fetched;          /* a status answer was received at least once */
    int http;             /* last HTTP status (or -1 connect, -2 timeout, -3 malformed) */
    char error[24];       /* last PM error code ("" = ok) */
    int installed, nslots;
    pm_slot_t slots[PM_MAX_SLOTS];
} pm_status_t;
/* parse a PM status JSON body into st (keeps st->id). 0 ok, -1 not JSON / ok:false (error filled) */
int pldmgr_parse_status(const char *body, pm_status_t *st);
/* parse GET info: returns 0 ok; fills version, api, enabled */
int pldmgr_parse_info(const char *body, char *version, size_t vcap, int *api, int *enabled);
/* error code of an ok:false reply, or "" */
void pldmgr_parse_error(const char *body, char *code, size_t cap);
/* percent-encode for query values (slot keys contain / and @) */
void pldmgr_urlenc(const char *in, char *out, size_t cap);
#endif
