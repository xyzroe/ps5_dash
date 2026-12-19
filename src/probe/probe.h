/* SPDX-License-Identifier: GPL-3.0-or-later */
/* M0 probe: /probe page + spike runner + report download. Only linked into ps5-dash-probe.elf. */
#ifndef PS5DASH_PROBE_H
#define PS5DASH_PROBE_H
#include "../core/http.h"
#include <stddef.h>
extern const http_route_t probe_routes[];
extern const size_t probe_nroutes;
void probe_init(int port, volatile int *quit, const char *version);
/* exposed for host tests */
int probe_spike_index(const char *id);   /* -1 if unknown */
#endif
