/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Registry: layers -> runtime tiles. M1 layers: manual tiles and signature tiles from config.json (signature data
   embedded in the ELF supplies name/url/check); the discovery layer (scan) arrives in M2. Also owns the health state
   of every tile and the state revision used for ETag/SSE. Thread-safe. */
#ifndef PS5DASH_REGISTRY_H
#define PS5DASH_REGISTRY_H
#include "config.h"
#include "health.h"
#include "platform.h"

typedef struct {
    char id[40];
    unsigned gen;                        /* config generation the job belongs to (stale reports are ignored) */
    int check_type, port;
    char path[128];
    int expect[8], nexpect;
} reg_job_t;

void registry_init(void);
/* parses signatures.json (schema 1); returns the number of signatures or -1 */
int registry_load_signatures(const char *json, size_t len);
int registry_sig_count(void);
/* user refresh: check this tile / every tile now, without waiting for its interval and without hysteresis */
void registry_recheck(const char *id);
void registry_recheck_all(void);
/* the scanner saw this port open: offline tiles on it are checked now */
void registry_port_open(int port);
/* apply fn to the tile's health under the lock; publishes the tile if its visible state changed. 0 = no such entry */
int registry_life(const char *id, void (*fn)(health_t *h, void *arg), void *arg);
/* process list snapshot (life.c): live processes of every tile with match.process; returns the number of tiles
   that are starting or stopping */
int registry_procs(const int *pids, char (*names)[PLAT_COMM_MAX], const int *stats, int n, long long now_ms);
int registry_transitions(void);
/* publish the tile again (something besides its health changed) */
void registry_touch(const char *id);
/* match.process regex of a signature into out; 1 if it has one */
/* process pattern of one port of a signature (port entry "process", else match.process); port <= 0: the signature's */
int registry_sig_process(const char *sig, int port, char *out, size_t cap);
/* port of a found further-port tile id "sig:<id>:<port>", 0 otherwise */
int registry_id_port(const char *id);
/* effective tile: signature fields fill what the tile leaves empty (name, url, check, icon, pm_id) */
void registry_resolve(const cfg_tile_t *t, cfg_tile_t *out);

/* config changed: add/remove/reset health entries (entries whose check is unchanged keep their state) */
void registry_sync(const cfg_t *c);
void registry_set_interval(int online_iv_s);
/* 1 + job if some check is due (the entry is marked in flight), else 0 */
int registry_next_due(long long now_ms, reg_job_t *job);
void registry_report(const char *id, unsigned gen, int ok, int rtt_ms, int status, long long now_ms);
/* 1 + copy if the tile has a health entry */
int registry_health(const char *id, health_t *out);

long registry_rev(void);
void registry_bump(void);
/* called (outside the lock) when a tile's visible state changed */
void registry_on_change(void (*cb)(const char *id));
/* M2: signatures array node (valid while the process runs; signatures are loaded once at start) */
const jnode_t *registry_signatures(void);
/* M2: extra runtime tiles (discovery layer) that also get health entries; fn is called by registry_sync without the
   registry lock held and must fill at most max tiles */
void registry_set_extra(int (*fn)(const cfg_t *c, cfg_tile_t *out, int max));
/* config tile -> what is shown (address of the found service etc., discovery.h disc_overlay); < 0 = not shown now */
void registry_set_overlay(int (*fn)(const cfg_tile_t *raw, cfg_tile_t *out));
#endif
