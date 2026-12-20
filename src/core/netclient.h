/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Blocking-with-deadline HTTP client for services on the console interface address (netif.h) (Payload Manager API in S8, later health probes). */
#ifndef PS5DASH_NETCLIENT_H
#define PS5DASH_NETCLIENT_H
#include <stddef.h>
/* <method> http://<interface ip>:<port><path> (no body); whole exchange bounded by timeout_ms.
   Returns HTTP status (>0), or -1 connect failed/refused, -2 timeout, -3 malformed reply.
   body (NUL-terminated, may be truncated to cap-1) receives the response body. */
int net_http_req(const char *method, int port, const char *path, const char *extra_headers, int timeout_ms, char *body, size_t cap);
/* same, to an explicit IPv4 address (network order), e.g. htonl(INADDR_LOOPBACK) */
#include <netinet/in.h>
int net_http_req_at(in_addr_t addr, const char *method, int port, const char *path, const char *extra_headers, int timeout_ms, char *body, size_t cap);
/* splits a raw HTTP response; returns status or -3; *body points into raw */
int net_http_split(const char *raw, size_t len, const char **body);
#endif
