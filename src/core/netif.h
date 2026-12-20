/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The console's network interface address. Services on the PS5 may listen on the interface address only (not on
   0.0.0.0), so every local connection (scan, probe, health, Payload Manager client) and the home-screen deeplink use
   the interface IPv4, like other PS5 apps. Loopback is only an emergency fallback when no interface is up (the UI
   shows "no network"). Choice: an UP, non-loopback, non-link-local IPv4; wired (eth*) before wireless before others.
   Host: the first such address (tests). PS5DASH_NETIF_IP overrides the choice (host tests only). Thread-safe. */
#ifndef PS5DASH_NETIF_H
#define PS5DASH_NETIF_H
#include <stddef.h>
#include <netinet/in.h>
/* re-reads the interfaces; returns 1 if the address changed since the last call (first call: 1) */
int netif_refresh(void);
/* dotted address into out ("127.0.0.1" in fallback); returns 1 = real interface, 0 = loopback fallback */
int netif_ip(char *out, size_t cap);
/* address in network order (refreshes once if never read) */
in_addr_t netif_addr(void);
int netif_is_fallback(void);
/* fills a sockaddr_in for the interface address and port */
void netif_sockaddr(struct sockaddr_in *a, int port);
#endif
