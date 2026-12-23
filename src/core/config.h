/* SPDX-License-Identifier: GPL-3.0-or-later */
/* config.json (schema 1, docs/archive/PLAN.md §6): model, validation, migrations, atomic save (tmp + fsync + rename, previous
   file kept as config.json.bak). cfg_t is ~100 KB: always heap-allocate it (worker stacks are 256 KB). */
#ifndef PS5DASH_CONFIG_H
#define PS5DASH_CONFIG_H
#include "json.h"
#include "jsonp.h"

#define CFG_SCHEMA      2
#define CFG_DEFAULT_PATTERN "dots"   /* replaces a removed built-in photo (schema 1 kind "builtin") */
#define CFG_MAX_TILES   64
#define CFG_MAX_GROUPS  16
#define CFG_MAX_PORTS   32
#define CFG_NAME_MAX    256     /* serialized {"lang":"text",...} object */

/* "http": GET path; a connection that answers no HTTP (banner, TLS, silence) still counts as online (health.c).
   The old "tcp" type is read as "http" (migration, docs/archive/CLEANUP.md). */
enum { CHECK_NONE = 0, CHECK_HTTP = 2 };

typedef struct {
    char id[40];            /* "man:u1" (added by hand); "sig:<signature id>" / "unk:<port>" / "self:<port>": edits of a
                               found service - only the changed fields are stored, the rest stays empty */
    char sig[48];           /* signatureId or "" */
    char name[CFG_NAME_MAX];/* JSON object, "" = none (signature name is used) */
    char url[256];
    char icon[96];
    int check_type, check_port;   /* CHECK_NONE with port 0 = not set (automatic); with a port = switched off */
    char check_path[128];
    int expect[8], nexpect; /* empty = any status < 500 */
    char pm_id[48];
    int hidden, order;
    char group[32];
} cfg_tile_t;

typedef struct { char id[32]; char name[CFG_NAME_MAX]; int order, collapsed; } cfg_group_t;

typedef struct {
    int port;
    char lang[8], theme[8], accent[8], tile_size[2];
    char bg_kind[8], bg_value[128], bg_fit[8];
    double bg_dim;
    int bg_blur;            /* px, 0..20 (M4) */
    int bg_scale;           /* pattern scale in %, 50..300, step 10 (schema 2) */
    char header_color[8];   /* "auto" or #rrggbb: text colour of the header (schema 2) */
    char icon_source[8];    /* default tile icon: "pm" (Payload Manager catalog icon) | "builtin" (glyph by keywords) */
    int tile_alpha;         /* tile background opacity in %, 40..100 (M4) */
    int health_interval_s, scan_interval_s, show_offline;
    int hw_enabled;         /* "PS5 status" page and GET /hw */
    int extra_ports[CFG_MAX_PORTS], nextra, exclude_ports[CFG_MAX_PORTS], nexclude;
} cfg_settings_t;

typedef struct {
    int schema_version;
    long rev;
    int next_id;            /* counter for man:u<N> ids */
    cfg_settings_t s;
    int ngroups, ntiles;
    cfg_group_t groups[CFG_MAX_GROUPS];
    cfg_tile_t tiles[CFG_MAX_TILES];
} cfg_t;

void cfg_defaults(cfg_t *c);

/* in-place migration of a parsed document to CFG_SCHEMA; returns the source version, -1 invalid, -2 newer */
int cfg_migrate(jnode_t *root);
/* full document -> c (runs cfg_migrate on a copy-free basis: root is modified). 0 ok, else err filled */
int cfg_from_json(cfg_t *c, jnode_t *root, char *err, size_t cap);
/* lenient variant (loading from disk): invalid tiles are dropped and listed in `skipped` instead of failing */
int cfg_from_json_ex(cfg_t *c, jnode_t *root, char *err, size_t cap, char *skipped, size_t scap);
/* partial=1: only present keys change (PUT settings / PATCH tile) */
int cfg_settings_from_json(cfg_settings_t *s, const jnode_t *o, int partial, char *err, size_t cap);
int cfg_tile_from_json(cfg_tile_t *t, const jnode_t *o, int partial, char *err, size_t cap);

void cfg_write_json(jbuf_t *j, const cfg_t *c);
void cfg_settings_json(jbuf_t *j, const cfg_settings_t *s);
void cfg_tile_json(jbuf_t *j, const cfg_tile_t *t);
int cfg_tile_find(const cfg_t *c, const char *id);   /* index or -1 */
/* 1 = added by hand (not an edit of a found service) */
int cfg_tile_manual(const cfg_tile_t *t);
/* 1 = the user changed something besides place and visibility */
int cfg_tile_edited(const cfg_tile_t *t);
/* replaces the group list; tiles of groups that are gone become ungrouped */
int cfg_groups_from_json(cfg_t *c, const jnode_t *g, char *err, size_t cap);

enum { CFG_LOADED = 0, CFG_DEFAULTS = 1, CFG_FROM_BAK = 2, CFG_BROKEN = 3, CFG_NEWER = 4, CFG_REPAIRED = 5 };
/* loads <dir>/config.json (falls back to .bak). notice gets a human-readable reason for non-0 results.
   CFG_BROKEN: the bad file was renamed to config.json.broken. CFG_NEWER: file kept, do not save over it. */
int cfg_load(const char *dir, cfg_t *c, char *notice, size_t cap);
/* 0 ok, -1 error (errno kept); err gets the failing step */
int cfg_save(const char *dir, const cfg_t *c, char *err, size_t cap);

/* first-port-of-url helper: "http://{host}:8080/x" -> 8080; scheme default otherwise; -1 bad */
int cfg_url_port(const char *url);
#endif
