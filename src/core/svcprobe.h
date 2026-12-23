/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Level C (docs/archive/PLAN.md §3.4): identify what listens on an open port and match it against signatures.json.
   I/O: quiet ports get a connect only (nothing sent, nothing read: elfldr 9020/9021 would run received bytes as an
   ELF); other ports: wait PROBE_BANNER_MS for a banner without sending (FTP "220", telnet), else one
   "GET <path> HTTP/1.0", reply read up to PROBE_MAX_BODY within PROBE_TIMEOUT_MS.
   Matching (pure, unit-tested), docs/API.md "Recognition": a port number alone never identifies a service. KNOWN needs
   evidence - a title of match.titles, an explicit header/title/server/body condition, the banner, or a running process
   (match.process) together with a listed port; quiet signatures are the exception (their port cannot be probed). A
   listed port with a plausible reply and nothing else is MAYBE. Best score wins, then confidence; a tie = no match.
   ports[0] is the main port, further entries are child ports of the same service (own name/path, same tile). */
#ifndef PS5DASH_SVCPROBE_H
#define PS5DASH_SVCPROBE_H
#include "jsonp.h"
#define PROBE_BANNER_MS   300
#define PROBE_TIMEOUT_MS  1500
#define PROBE_MAX_BODY    32768
enum { PR_CLOSED = 0, PR_TCP, PR_BANNER, PR_HTTP };
typedef struct {
    int port, kind;            /* PR_* */
    int status;                /* HTTP status */
    int telnet;                /* banner starts with a telnet IAC byte */
    char server[96], auth[96], title[128], banner[128];
    char headers[2048];        /* raw header block (lines after the status line) */
    char *body; size_t blen;   /* malloc'd (NUL-terminated), free with probe_free */
    char path[128];            /* path that produced this reply */
} probe_res_t;
/* the quiet list from PLAN §3.3 (independent of signatures) */
int probe_port_is_quiet(int port);
/* ports that must never be connected to at all (scan, probe, health): the connection itself is a command */
int probe_port_is_never(int port);
/* fills r; quiet=1: connect only. path for HTTP (NULL = "/"). Returns r->kind. */
int probe_port(int port, int quiet, const char *path, int timeout_ms, probe_res_t *r);
/* same for a port already known to speak HTTP: no banner wait */
int probe_http(int port, const char *path, int timeout_ms, probe_res_t *r);
/* host tests: counts requests this process sent to probe_watch_port (a fake's byte counter also sees foreign
   scanners on the same address, e.g. another ps5-dash under test, and made the quiet-port check flaky) */
extern volatile int probe_watch_port, probe_watch_sends;
void probe_free(probe_res_t *r);
/* value of header `name` (case-insensitive) into out; 1 if present */
int probe_header(const probe_res_t *r, const char *name, char *out, size_t cap);
/* score of one signature for result r (procs: running process names, may be NULL); *ok = PM_* */
enum { PM_NONE = 0, PM_MAYBE, PM_KNOWN };
int probe_score(const jnode_t *sig, const probe_res_t *r, const char *const *procs, int nprocs, int *ok);
/* best signature for r among sigs (array node); returns the node or NULL (unknown); *score filled */
const jnode_t *probe_match(const jnode_t *sigs, const probe_res_t *r, const char *const *procs, int nprocs, int *score);
const jnode_t *probe_match_level(const jnode_t *sigs, const probe_res_t *r, const char *const *procs, int nprocs, int level, int *score);
/* the signature's (tcp) ports[] entry for `port` or NULL; *index = position (0 = main port) */
const jnode_t *probe_sig_port(const jnode_t *sig, int port, int *index);
/* display name from the reply itself (title, X-App-Name, auth realm, JSON name, metrics, Server, FTP/SSH banner) */
int probe_autoname(const probe_res_t *r, char *out, size_t cap);
/* 1 if any signature listing `port` is quiet */
int probe_sig_quiet_port(const jnode_t *sigs, int port);
/* distinct HTTP paths to try on `port` (signatures that list it; always "/" first); returns the count (<= max) */
int probe_paths_for_port(const jnode_t *sigs, int port, const char **out, int max);
#endif
