/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Guarded scratch memory and symbol lookup of the hardware sensors, shared with the probe (src/probe/hw_sce*.c). */
#ifndef PS5DASH_HWSTAT_PS5_H
#define PS5DASH_HWSTAT_PS5_H
#include "ps5util.h"
#include <pthread.h>
#include <stddef.h>

#define HW_GUARD_BYTES 16384
extern pthread_mutex_t hw_sens_mu;      /* held around every use of the scratch slots */
void *hw_ksym(const char *name);        /* from libkernel_sys / libkernel / libkernel_web, NULL if absent */
/* scratch: pages * 16 KB read/write + 16 KB PROT_NONE behind it; slot 0..7 = independent region */
unsigned char *hw_gmap(int slot, size_t pages);
/* the last `bytes` of a slot: a longer write than expected faults instead of corrupting memory */
unsigned char *hw_tail(int slot, size_t pages, size_t bytes);
/* sysctl kern.proc into a static buffer (hw_sens_mu not needed, one caller at a time); stride = ki_structsize */
unsigned char *hw_procs_buf(size_t *len);
/* title id of a running game (hw_sens_mu held): 0 ok, HW_RC_MISSING, else none (e.g. suspended) */
int hw_app_title(int pid, char title[10]);
#endif
