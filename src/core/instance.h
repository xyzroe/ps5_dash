/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Single instance by lock port: if <base> is held by an older ps5-dash, ask it to quit (POST /api/v1/shutdown)
   and take the port over; if a foreign service holds it, use the first free port of base+1..base+span. */
#ifndef PS5DASH_INSTANCE_H
#define PS5DASH_INSTANCE_H
/* returns the listening fd (or -1); *port = bound port; *took_over = 1 if an older copy was asked to quit */
int instance_acquire(int base, int span, int *port, int *took_over);
#endif
