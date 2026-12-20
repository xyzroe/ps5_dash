/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Run-time symbol resolution shared by the PS5 modules (platform_ps5.c implements it). */
#ifndef PS5DASH_PS5UTIL_H
#define PS5DASH_PS5UTIL_H
/* symbol by name (by_nid = 0) or NID (by_nid = 1) from an already loaded system library; NULL if absent */
void *ps5_dsym(const char *lib, const char *name, int by_nid);
/* loads /system/common/lib/<lib> into this process if needed (sceKernelLoadStartModule); 0 ok */
int ps5_load_lib(const char *lib);
#endif
