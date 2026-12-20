/* SPDX-License-Identifier: GPL-3.0-or-later */
/* sysctl MIB walk ({0,2} next, {0,1} name, {0,4} format), value formatting, privacy masking. Portable (host + PS5). */
#include "hw.h"
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/sysctl.h>
#include <time.h>

#ifndef CTL_MAXNAME
#define CTL_MAXNAME 24
#endif

/* own ctype: the libc ctype macros may pull locale imports that are not in scripts/allowed-imports.txt */
static int is_d(int c) { return c >= '0' && c <= '9'; }
static int is_x(int c) { return is_d(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static int is_an(int c) { return is_d(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int r_next(void *c, const int *mib, size_t n, int *out, size_t *outn) {
    (void)c; int q[CTL_MAXNAME + 2] = { 0, 2 };
    if (n > CTL_MAXNAME) return -1;
    memcpy(q + 2, mib, n * sizeof *mib);
    size_t ol = CTL_MAXNAME * sizeof(int);
    if (sysctl(q, (u_int)(n + 2), out, &ol, NULL, 0)) return -1;
    *outn = ol / sizeof(int);
    return *outn ? 0 : -1;
}
static int r_name(void *c, const int *mib, size_t n, char *buf, size_t cap) {
    (void)c; int q[CTL_MAXNAME + 2] = { 0, 1 };
    memcpy(q + 2, mib, n * sizeof *mib);
    size_t l = cap - 1;
    if (sysctl(q, (u_int)(n + 2), buf, &l, NULL, 0)) return -1;
    buf[l < cap ? l : cap - 1] = 0;
    return 0;
}
static int r_fmt(void *c, const int *mib, size_t n, unsigned *kind, char *fmt, size_t cap) {
    (void)c; int q[CTL_MAXNAME + 2] = { 0, 4 };
    char b[256]; size_t l = sizeof b - 1;
    memcpy(q + 2, mib, n * sizeof *mib);
    if (sysctl(q, (u_int)(n + 2), b, &l, NULL, 0) || l < sizeof(unsigned)) return -1;
    b[l] = 0;
    memcpy(kind, b, sizeof *kind);
    snprintf(fmt, cap, "%s", b + sizeof(unsigned));
    return 0;
}
static int r_get(void *c, const int *mib, size_t n, void *buf, size_t *len, size_t *full) {
    (void)c; size_t need = 0;
    if (sysctl((int *)mib, (u_int)n, NULL, &need, NULL, 0)) { *full = 0; return errno ? errno : EIO; }
    *full = need;
    size_t l = *len;
    if (sysctl((int *)mib, (u_int)n, buf, &l, NULL, 0) && errno != ENOMEM) return errno ? errno : EIO;
    *len = l > *len ? *len : l;
    return 0;
}
const hw_sysctl_ops_t hw_sysctl_real = { NULL, r_next, r_name, r_fmt, r_get };

static long mono_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void hw_sysctl_walk(const hw_sysctl_ops_t *ops, int (*skip)(const char *), void (*inflight)(const char *),
                    int max_oids, long deadline_ms, hw_oid_cb cb, void *u, hw_walk_stats_t *st) {
    int mib[CTL_MAXNAME], nx[CTL_MAXNAME];
    size_t n = 1, nn;
    static _Thread_local unsigned char val[HW_SYSCTL_VALMAX];
    memset(st, 0, sizeof *st);
    mib[0] = 0;                                   /* start before the first top-level node */
    int first = 1;
    while (1) {
        if (max_oids > 0 && st->visited >= max_oids) { st->stopped = 1; break; }
        if (deadline_ms && mono_ms() > deadline_ms) { st->stopped = 2; break; }
        if (ops->next(ops->ctx, mib, first ? 1 : n, nx, &nn)) break;
        first = 0;
        if (nn == n && !memcmp(nx, mib, n * sizeof *mib)) break;  /* no progress */
        memcpy(mib, nx, nn * sizeof *mib); n = nn;
        if (mib[0] == 0) continue;               /* sysctl internals {0,..} */
        st->visited++;
        char name[256], fmt[64] = "";
        unsigned kind = 0;
        if (ops->name(ops->ctx, mib, n, name, sizeof name)) { st->errors++; continue; }
        ops->fmt(ops->ctx, mib, n, &kind, fmt, sizeof fmt);
        hw_oid_t o = { name, kind, fmt, NULL, 0, 0, 0 };
        if ((kind & 0xf) == 1 || (skip && skip(name))) { o.err = -1; st->skipped++; }
        else {
            if (inflight) inflight(name);
            size_t len = sizeof val, full = 0;
            int e = ops->get(ops->ctx, mib, n, val, &len, &full);
            if (e) { o.err = e; st->errors++; }
            else { o.val = val; o.len = len; o.full = full; st->read++; if (full > len) st->truncated++; }
        }
        if (cb && cb(u, &o)) { st->stopped = 3; break; }
    }
    if (inflight) inflight(NULL);
}

const char *hw_sysctl_type_name(unsigned kind) {
    static const char *t[] = { "?", "node", "int", "string", "s64", "opaque", "uint", "long", "ulong", "u64",
                               "u8", "u16", "s8", "s16", "s32", "u32" };
    return t[kind & 0xf];
}

char *hw_sysctl_format(unsigned kind, const char *fmt, const void *val, size_t len, char *out, size_t cap) {
    size_t o = 0; out[0] = 0;
    const unsigned char *p = val;
    unsigned t = kind & 0xf;
#define PUT(...) do { if (o < cap) { int w_ = snprintf(out + o, cap - o, __VA_ARGS__); if (w_ > 0) o += (size_t)w_; } } while (0)
    if (t == 3) {                                  /* string: printable, stop at NUL */
        for (size_t i = 0; i < len && p[i] && o + 1 < cap; i++) out[o++] = (p[i] >= 32 && p[i] < 127) ? (char)p[i] : '.';
        if (o >= cap) o = cap - 1;
        out[o] = 0;
        return out;
    }
    size_t w = 0; int sgn = 0;
    switch (t) {
    case 2: case 14: w = 4; sgn = 1; break;  case 6: case 15: w = 4; break;
    case 4: w = 8; sgn = 1; break;           case 9: w = 8; break;
    case 7: w = sizeof(long); sgn = 1; break; case 8: w = sizeof(long); break;
    case 10: w = 1; break; case 11: w = 2; break; case 12: w = 1; sgn = 1; break; case 13: w = 2; sgn = 1; break;
    }
    if (w && len >= w && len % w == 0 && len / w <= 64) {
        for (size_t i = 0; i < len / w; i++) {
            long long v = 0; unsigned long long uv = 0;
            if (w == 1) { uv = p[i]; v = (int8_t)p[i]; }
            else if (w == 2) { uint16_t x; memcpy(&x, p + i * 2, 2); uv = x; v = (int16_t)x; }
            else if (w == 4) { uint32_t x; memcpy(&x, p + i * 4, 4); uv = x; v = (int32_t)x; }
            else { uint64_t x; memcpy(&x, p + i * 8, 8); uv = x; v = (int64_t)x; }
            if (sgn) PUT("%s%lld", i ? " " : "", v); else PUT("%s%llu", i ? " " : "", uv);
        }
        return out;
    }
    /* opaque / odd size: hex, at most 256 bytes */
    PUT("[%s %zu B]", fmt && *fmt ? fmt : "opaque", len);
    for (size_t i = 0; i < len && i < 256; i++) PUT("%s%02x", i ? "" : " ", p[i]);
    if (len > 256) PUT("...");
#undef PUT
    return out;
}

/* ---- skip rules: huge tables, per-process handlers, kernel buffers, debug knobs ---- */
int hw_sysctl_skip_builtin(const char *n) {
    static const char *pre[] = { "kern.proc.", "kern.file", "kern.ttys", "kern.msgbuf", "kern.geom.conf",
        "kern.vnode", "kern.cryptodevallowsoft", "kern.lockf", "kern.malloc_stats", "kern.sched.topology_spec",
        "debug.", "vm.pmap.", "vm.phys_", "vm.vmtotal", "net.inet.tcp.pcblist", "net.inet.udp.pcblist",
        "net.inet.raw.pcblist", "net.inet6.", "net.local.", "net.route", "net.link.generic.ifdata", "net.inet.tcp.fastopen",
        "kern.random.", "kern.arandom", "kern.corefile", "security.", "kern.ipc.", "vfs.cache.", NULL };
    for (int i = 0; pre[i]; i++) if (!strncmp(n, pre[i], strlen(pre[i]))) return 1;
    return 0;
}

static int ci_has(const char *s, const char *w) {
    size_t l = strlen(w);
    for (; *s; s++) {
        size_t i = 0;
        while (i < l && s[i] && lower((unsigned char)s[i]) == w[i]) i++;
        if (i == l) return 1;
    }
    return 0;
}
int hw_name_sensitive(const char *n) {
    static const char *w[] = { "serial", "psid", "idps", "openpsid", "hostuuid", "hostid", "uuid", "macaddr",
        "mac_addr", "hwaddr", "ether", "hostname", "nodename", "domainname", "console_id", "consoleid", "account",
        "ident", "bdaddr", "wwn", "eui", NULL };
    for (int i = 0; w[i]; i++) if (ci_has(n, w[i])) return 1;
    return 0;
}

static int hexd(char c) { return is_x((unsigned char)c); }
void hw_mask_text(char *s) {
    for (char *p = s; *p; p++) {
        if (p != s && (is_an((unsigned char)p[-1]) || p[-1] == ':' || p[-1] == '.')) continue;
        /* MAC: hh:hh:hh:hh:hh:hh (or '-') */
        int mac = 1;
        for (int i = 0; i < 17 && mac; i++) {
            if (i % 3 == 2) mac = p[i] == ':' || p[i] == '-';
            else mac = hexd(p[i]);
        }
        if (mac && !is_an((unsigned char)p[17])) {
            for (int i = 0; i < 17; i++) if (p[i] != ':' && p[i] != '-') p[i] = 'x';
            p += 16; continue;
        }
        /* IPv4: d.d.d.d (1-3 digits each) */
        char *q = p; int parts = 0;
        while (parts < 4) {
            int d = 0;
            while (d < 3 && is_d((unsigned char)q[d])) d++;
            if (!d || is_d((unsigned char)q[d])) break;
            q += d; parts++;
            if (parts < 4) { if (*q != '.') break; q++; }
        }
        if (parts == 4 && !is_an((unsigned char)*q) && *q != '.') {
            for (char *r = p; r < q; r++) if (*r != '.') *r = 'x';
            p = q - 1;
        }
    }
}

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
