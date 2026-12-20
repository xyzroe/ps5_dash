/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Address of the console's network interface (LAN IPv4). Owner rule: services are reached on the interface
   address, not on 127.0.0.1. Thin wrapper so the M2 netif module can replace it in one line.
   Host tests may pin it with PS5DASH_HOST_IP. Loopback only as the last fallback (no interface up). */
#ifndef PS5DASH_HOSTADDR_H
#define PS5DASH_HOSTADDR_H
#include <stddef.h>
/* first non-loopback IPv4 ("192.168.1.20"); "127.0.0.1" if none. Returns 1 if it is a real interface address. */
int hostaddr_ip(char *out, size_t cap);
#endif
