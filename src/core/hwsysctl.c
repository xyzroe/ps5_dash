/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "hwdec.h"
#include <string.h>
#include <sys/types.h>
#include <sys/sysctl.h>
#ifndef CTL_MAXNAME
#define CTL_MAXNAME 24
#endif

int hw_sysctlbyname(const char *name, void *old, size_t *oldlen) {
    int q[2] = { 0, 3 }, mib[CTL_MAXNAME];
    size_t ml = sizeof mib;
    if (sysctl(q, 2, mib, &ml, (void *)name, strlen(name))) return -1;
    return sysctl(mib, (u_int)(ml / sizeof(int)), old, oldlen, NULL, 0);
}
int hw_sysctl_num(const char *name, long long *v) {
    unsigned char b[8] = { 0 }; size_t l = sizeof b;
    if (hw_sysctlbyname(name, b, &l)) return -1;
    if (l == 4) { int32_t x; memcpy(&x, b, 4); *v = x; }
    else if (l == 8) { int64_t x; memcpy(&x, b, 8); *v = x; }
    else if (l == 2) { int16_t x; memcpy(&x, b, 2); *v = x; }
    else if (l == 1) *v = b[0];
    else return -1;
    return 0;
}
