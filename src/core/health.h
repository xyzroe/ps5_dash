/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Health checks of tiles (tcp connect / http status on the interface address, netif.h) with hysteresis:
   - online tiles are checked every health_interval_s (5 s), offline ones every HEALTH_OFFLINE_S (30 s);
   - one failed check of an online tile is retried after HEALTH_RETRY_MS; only the second failure in a row marks it
     offline, so a stopped service turns offline within interval + ~1 s and a single dropped connect does not blink. */
#ifndef PS5DASH_HEALTH_H
#define PS5DASH_HEALTH_H

#define HEALTH_OFFLINE_S   30
#define HEALTH_RETRY_MS    1000
#define HEALTH_TIMEOUT_MS  1500

enum { HS_UNKNOWN = 0, HS_CHECKING, HS_ONLINE, HS_OFFLINE };
const char *health_state_name(int st);   /* "unknown" | "checking" | "online" | "offline" */

typedef struct {
    int state, fails, rtt_ms, status;    /* status: last HTTP status, -1 refused, -2 timeout, -3 bad reply */
    long long next_ms;                   /* monotonic ms of the next check */
} health_t;

/* applies one check result; returns 1 if the visible state (or rtt bucket) changed */
int health_step(health_t *h, int ok, int rtt_ms, int status, long long now_ms, int online_iv_s);

/* checks; return 1 = ok, 0 = failed; *rtt_ms and *status filled */
int health_check_tcp(int port, int timeout_ms, int *rtt_ms, int *status);
int health_check_http(int port, const char *path, const int *expect, int nexpect, int timeout_ms, int *rtt_ms, int *status);

long long health_now_ms(void);

/* background thread: checks due tiles from the registry until *quit */
int health_start(volatile int *quit);
#endif
