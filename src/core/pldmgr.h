/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Payload Manager client (docs/archive/PLAN.md §3.5, PM's PAYLOAD_API.md, API level 1). The browser cannot call PM (it
   rejects foreign Origin/Referer), so ps5-dash does it: UI -> POST /api/v1/tiles/{id}/launch -> here ->
   http://<console LAN IP>:8084/api/v1/... with X-PLDMGR-Request: 1 and no Origin.
   One background thread: GET info at start and every 10 min, GET status?id= for every pm_id of the config (cache),
   the catalog (/repository_payloads: ids, names, icon keys) and the icons of the watched ids (/repository_icons,
   cached in <data>/cache/icons, served as /icon/pm/<file>). Launch runs as a task in its own thread; progress and
   the result go out as SSE "task" events, cache changes as SSE "pldmgr" (the client reloads GET state). Thread-safe. */
#ifndef PS5DASH_PLDMGR_H
#define PS5DASH_PLDMGR_H
#include "json.h"
#include <stddef.h>

#define PM_PORT_DEFAULT 8084
#define PM_ID_MAX 48

/* the list of pm_ids to watch (api fills from the resolved tiles; called from the pldmgr thread) */
typedef int (*pldmgr_ids_fn)(char (*ids)[PM_ID_MAX], int max);
/* port: 0 = PM_PORT_DEFAULT (host tests: PS5DASH_PM_PORT); icon_dir: cache of PM icons (<data>/cache/icons).
   Starts the thread. 0 ok, -1 failed */
int pldmgr_start(volatile int *quit, pldmgr_ids_fn ids, int port, const char *icon_dir);
/* the watched ids changed (config commit): fetch status (and icons) of new ids soon */
void pldmgr_kick(void);
/* called (outside pldmgr locks) whenever the cache changed; api bumps the state rev */
void pldmgr_on_change(void (*cb)(void));

/* begin: a launch was accepted (before its task runs); result (task thread): code NULL = Payload Manager started the
   payload. No locks held */
void pldmgr_on_launch(void (*begin)(const char *tile), void (*result)(const char *tile, const char *code, int elapsed_ms));

/* state.pldmgr object */
void pldmgr_state_json(jbuf_t *j);
/* GET /api/v1/pm/catalog: {"payloads":[{id,name,installed}]} from PM's catalog (for binding a tile to a payload) */
void pldmgr_catalog_json(jbuf_t *j);
/* cached icon file name (in pldmgr_icon_dir()) of a payload, 1 if there is one */
int pldmgr_icon_file(const char *pm_id, char *file, size_t cap);
const char *pldmgr_icon_dir(void);
/* 1 if PM reported the payload as installed */
int pldmgr_installed(const char *pm_id);
/* tile part: writes the value of "pm" (object or null); launch = installed && !online && API usable.
   online: 1 yes, 0 not known (a launch in the last 20 s hides the button), -1 certainly not running */
void pldmgr_tile_json(jbuf_t *j, const char *pm_id, int online, int *launch);

/* POST tiles/{id}/launch: checks the cache and starts a task. Returns the HTTP status:
   202 (task_id filled), 503 (PM unavailable / API off / too old), 409 (not installed, running, busy, ambiguous slot),
   400 (bad slot). *err = error code for {"error":{"code"}} when != 202. */
int pldmgr_launch(const char *tile_id, const char *pm_id, int online, const char *slot,
                  char *task_id, size_t cap, const char **err);

/* ---- pure helpers (unit tests) ---- */
typedef struct {
    char slot[96], kind[8];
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
/* catalog entry of GET /repository_payloads (PM's UI route; multi- and single-source answers) */
typedef struct { char id[PM_ID_MAX], name[64], source[64], icon_key[72]; } pm_cat_t;
#define PM_CAT_MAX 256
/* number of entries (deduplicated by id), -1 not JSON */
int pldmgr_parse_catalog(const char *body, pm_cat_t *out, int max);
/* icon <key> of a GET /repository_icons answer: base64 data URI decoded into out, validated by content (PNG/JPEG,
   safe SVG). Returns MT_PNG/MT_JPEG/MT_SVG (media.h) and *len, or MT_NONE */
int pldmgr_find_icon(const char *icons_json, const char *key, unsigned char *out, size_t cap, size_t *len);
#endif
