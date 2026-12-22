/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Server-Sent Events for /api/v1/events: a ring of recent events with sequence numbers; every stream (one worker
   thread each, at most SSE_MAX_CLIENTS) sends what it has not seen yet. A client that fell behind the ring gets a
   `resync` event (it reloads GET state). Heartbeat comment every 15 s keeps proxies and the console browser happy. */
#ifndef PS5DASH_SSE_H
#define PS5DASH_SSE_H

#define SSE_MAX_CLIENTS 6
#define SSE_RING        64

/* queue an event; data must be one line of JSON (no newlines) */
void sse_publish(const char *event, const char *data);
/* serve one stream on fd until the client goes away or *quit; returns 0, or -1 if too many clients (nothing sent) */
int sse_serve(int fd, volatile int *quit, const char *hello_event, const char *hello_data);
int sse_clients(void);
/* topics: events only for streams that asked for them. The ring is shared, so topic events are not stored there: only
   the latest one is kept; a stream that missed one gets the full document from `full` (malloc'ed) instead */
#define SSE_HW 1
void sse_publish_topic(int topic, const char *event, const char *data);
int sse_clients_topic(int topic);
int sse_serve_topics(int fd, volatile int *quit, const char *hello_event, const char *hello_data, int topics, char *(*full)(void));
void sse_wake_all(void);   /* on shutdown */
#endif
