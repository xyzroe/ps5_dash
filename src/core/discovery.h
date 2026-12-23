/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Discovery layer (docs/archive/PLAN.md §3): scanner thread = level A (process names, every 5 s), (A' listening ports per
   process rejected: S2 FAIL on 12.60), B (quick scan of known ports at
   start, every scan_interval_s and on request; full 1-65535 only on request) and C (probe + signature match).
   Keeps what was found in memory and in <data>/state.json and turns it into runtime tiles the config does not
   already have ("sig:<id>" for recognised services, "unk:<port>" for unknown ones). The config keeps only what the
   user changed about them (disc_overlay adds the rest). A found service without edits that has not been seen for
   24 h is `inactive`. Thread-safe. */
#ifndef PS5DASH_DISCOVERY_H
#define PS5DASH_DISCOVERY_H
#include "config.h"
#include "json.h"
#define DISC_MAX          128
#define DISC_INACTIVE_S   (24 * 3600)
#define DISC_FORGET_S     (7 * 24 * 3600)
#define DISC_PROC_S       5
#define DISC_NETIF_S      10
#define DISC_ID_WORKERS   8      /* level C probes in parallel (quick scan <= 3 s with 16 open ports) */
#define DISC_SELF_SIG     "@self" /* marker in dentry.sig / state.json for our own copies */
#define DISC_OWN_FIRST    10000  /* our base port .. fallback range */
#define DISC_OWN_LAST     10009
typedef struct {
    int port, kind;              /* kind: PR_* from svcprobe.h */
    int unknown, is_new, inactive, present;
    int self;                    /* another ps5-dash copy (answers with X-PS5Dash): listed with the unknown services */
    char title[128];             /* page title / banner / derived name (probe_autoname) */
    char guess[48];              /* unknown: signature whose port fits, nothing else ("maybe") */
    int system;                  /* a service of the console itself (signature system: true): shown like unknown */
    long long first_seen, last_seen;
} disc_meta_t;
/* sigs = signatures array node (stays valid for the process lifetime) */
void disc_init(const char *data_dir, const void *sigs);
int disc_start(volatile int *quit);
/* 0 = started, 1 = a scan is already running (nothing changed) */
int disc_request_scan(int full);
/* from the config: extra/exclude ports, ports of manual tiles, scan interval; self_port = our HTTP port */
void disc_set_user(const cfg_t *c, int self_port);
/* called (no locks held) when the set of found services changed / the interface address changed */
void disc_on_change(void (*cb)(void));
void disc_on_netif(void (*cb)(void));
/* the "scan" object of GET state (and of SSE "scan" events) */
void disc_scan_json(jbuf_t *j);
/* runtime tiles for found services the config does not cover; returns the count */
int disc_tiles(const cfg_t *c, cfg_tile_t *out, disc_meta_t *meta, int max);
/* 1 = never listed: silent sockets in our own port range, Transmission's BitTorrent peer ports */
int disc_ignored_port(int port, int kind, const char *sig);
/* config tile -> effective tile: a found service fills what the user did not change (address, check, signature).
   1 = the service is known to discovery (meta filled), 0 = not, -1 = nothing to show (only a place is stored and the
   service is not there) */
int disc_overlay(const cfg_tile_t *raw, cfg_tile_t *out, disc_meta_t *meta);
/* found tile (as disc_tiles builds it) by id; 1 if found */
int disc_get(const cfg_t *c, const char *id, cfg_tile_t *out, disc_meta_t *meta);
/* 1 = a tile name the user never chose ("Service :<port>", "Maybe X (:<port>)", the unknown page title, empty):
   a hand-made tile with such a name takes the recognised signature's name */
int disc_placeholder_name(const char *name, int port, const char *title);
/* host tests: run one scan synchronously (no thread needed); returns the number of found services */
int disc_scan_now(int full);
#endif
