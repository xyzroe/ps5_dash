/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Health checks of tiles (HTTP status on the interface address, netif.h; non-HTTP services count as online when they accept) with hysteresis:
   - online tiles are checked every health_interval_s (5 s), offline ones every HEALTH_OFFLINE_S (10 s);
   - one failed check of an online tile is retried after HEALTH_RETRY_MS; only the second failure in a row marks it
     offline, so a stopped service turns offline within interval + ~1 s and a single dropped connect does not blink;
   - an expected change (launch / stop / refresh, life.h) sets a phase: checks every HEALTH_FAST_MS, no hysteresis. */
#ifndef PS5DASH_HEALTH_H
#define PS5DASH_HEALTH_H

#define HEALTH_OFFLINE_S   10
#define HEALTH_RETRY_MS    1000
#define HEALTH_TIMEOUT_MS  1500
#define HEALTH_FAST_MS     1000      /* while starting / stopping */
#define HEALTH_START_MS    60000     /* "starting" lasts at most this long after the launch was confirmed */
#define HEALTH_EXITED_MS   5000      /* the process was seen and is gone for this long: the start failed */
#define HEALTH_WORKERS     4         /* one silent service (1.5 s) must not delay the other tiles */

enum { HS_UNKNOWN = 0, HS_CHECKING, HS_ONLINE, HS_OFFLINE };
enum { HP_NONE = 0, HP_STARTING, HP_STOPPING, HP_FAILED };
enum { PROC_UNKNOWN = 0, PROC_ABSENT, PROC_ALIVE };
const char *health_state_name(int st);   /* "unknown" | "checking" | "online" | "offline" */

typedef struct {
    int state, fails, rtt_ms, status;    /* status: last HTTP status, 0 accepted without HTTP, -1 refused, -2 timeout */
    long long next_ms;                   /* monotonic ms of the next check */
    int phase;                           /* HP_*: an expected transition, shown instead of the state */
    int quiet;                           /* starting because its process appeared, not launched by us: no "failed" */
    int http_seen;                       /* it once answered with a real HTTP status */
    int strict;                          /* status 0 (accepted, silent) is not "online": the listening socket of a
                                            process stuck in exit() still accepts on 12.60 */
    int force;                           /* this check was asked for by the user: no hysteresis */
    int seen;                            /* its process was seen during this start */
    int proc, pid;                       /* PROC_*, newest live pid (signatures with match.process) */
    long long phase_ms, deadline_ms, gone_ms;
    char reason[24];                     /* HP_FAILED: why (docs/API.md stateReason) */
} health_t;

/* what the client sees: "starting" | "stopping" | "failed" or the state name */
const char *health_view(const health_t *h);
void health_launch(health_t *h, long long now_ms, int quiet);
void health_launch_ack(health_t *h, long long now_ms);                 /* Payload Manager started it: 60 s from now */
void health_launch_fail(health_t *h, const char *reason, long long now_ms);
void health_stop_begin(health_t *h, long long now_ms);
void health_stop_end(health_t *h, int ok, int stuck, long long now_ms);
/* newest live pid of the tile's process, 0 = none */
void health_proc(health_t *h, int pid, long long now_ms);

/* applies one check result; returns 1 if the visible state (or rtt bucket) changed */
int health_step(health_t *h, int ok, int rtt_ms, int status, long long now_ms, int online_iv_s);

/* checks; return 1 = ok, 0 = failed; *rtt_ms and *status filled */
int health_check_http(int port, const char *path, const int *expect, int nexpect, int timeout_ms, int *rtt_ms, int *status);

long long health_now_ms(void);

/* background thread: checks due tiles from the registry until *quit */
int health_start(volatile int *quit);
#endif
