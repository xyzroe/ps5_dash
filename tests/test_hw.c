/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host unit tests of the probe hardware module: sysctl walk on a mock tree, value formatting, masking,
   skip rules, timeout wrapper, crash marker -> skip list, report section; plus a real walk of the host tree. */
#include "../src/probe/hw.h"
#include "../src/core/task.h"
#include "../src/core/json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* mock tree: 4 OIDs */
typedef struct { int mib[3]; size_t n; const char *name; unsigned kind; const char *fmt; const void *val; size_t len; } moid_t;
static const int v_int = 42; static const long long v_q = -5; static const char v_str[] = "hello 192.168.1.20";
static const unsigned char v_op[] = { 1, 2, 3, 4, 5 };
static const moid_t T[] = {
    { { 1, 1 }, 2, "kern.ostype", 3, "A", v_str, sizeof v_str },
    { { 1, 2 }, 2, "kern.serialno", 3, "A", v_str, sizeof v_str },
    { { 1, 5, 1 }, 3, "kern.proc.all", 5, "S,proc", v_op, 5 },
    { { 2, 1 }, 2, "hw.ncpu", 2, "I", &v_int, 4 },
    { { 2, 3 }, 2, "hw.big", 4, "Q", &v_q, 8 },
    { { 3, 1 }, 2, "dev.node", 1, "N", NULL, 0 },
    { { 4, 1 }, 2, "dev.blob", 5, "S,x", v_op, 5 },
};
#define NT (int)(sizeof T / sizeof *T)
static int find(const int *mib, size_t n) {
    for (int i = 0; i < NT; i++) if (T[i].n == n && !memcmp(T[i].mib, mib, n * sizeof(int))) return i;
    return -1;
}
static int cmp(const int *a, size_t an, const int *b, size_t bn) {
    for (size_t i = 0; i < an && i < bn; i++) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return an < bn ? -1 : an > bn;
}
static int m_next(void *c, const int *mib, size_t n, int *out, size_t *on) {
    (void)c;
    for (int i = 0; i < NT; i++) if (cmp(T[i].mib, T[i].n, mib, n) > 0) { memcpy(out, T[i].mib, T[i].n * sizeof(int)); *on = T[i].n; return 0; }
    return -1;
}
static int m_name(void *c, const int *mib, size_t n, char *b, size_t cap) { (void)c; int i = find(mib, n); if (i < 0) return -1; snprintf(b, cap, "%s", T[i].name); return 0; }
static int m_fmt(void *c, const int *mib, size_t n, unsigned *k, char *f, size_t cap) { (void)c; int i = find(mib, n); if (i < 0) return -1; *k = T[i].kind; snprintf(f, cap, "%s", T[i].fmt); return 0; }
static int m_get(void *c, const int *mib, size_t n, void *b, size_t *len, size_t *full) {
    (void)c; int i = find(mib, n); if (i < 0) return 2;
    *full = T[i].len; size_t l = T[i].len < *len ? T[i].len : *len; memcpy(b, T[i].val, l); *len = l; return 0;
}
static const hw_sysctl_ops_t MOCK = { NULL, m_next, m_name, m_fmt, m_get };

static char seen[1024]; static int inflights;
static int cb(void *u, const hw_oid_t *o) {
    (void)u; char v[256];
    if (o->err == -1) snprintf(v, sizeof v, "SKIP");
    else if (hw_name_sensitive(o->name)) snprintf(v, sizeof v, "<masked>");
    else { hw_sysctl_format(o->kind, o->fmt, o->val, o->len, v, sizeof v); hw_mask_text(v); }
    size_t l = strlen(seen); snprintf(seen + l, sizeof seen - l, "%s=%s;", o->name, v);
    return 0;
}
static void inf(const char *n) { if (n) inflights++; }

static int slow(jbuf_t *j, void *a) { (void)a; sleep(2); jb_puts(j, "1"); return 0; }
static int realcb(void *u, const hw_oid_t *o) { (void)o; (*(int *)u)++; return 0; }

int main(void) {
    hw_walk_stats_t st;
    hw_sysctl_walk(&MOCK, hw_sysctl_skip_builtin, inf, 0, 0, cb, NULL, &st);
    CHECK(st.visited == NT);
    CHECK(strstr(seen, "kern.ostype=hello xxx.xxx.x.xx;") != NULL);
    CHECK(strstr(seen, "kern.serialno=<masked>;") != NULL);
    CHECK(strstr(seen, "kern.proc.all=SKIP;") != NULL);
    CHECK(strstr(seen, "hw.ncpu=42;") != NULL);
    CHECK(strstr(seen, "hw.big=-5;") != NULL);
    CHECK(strstr(seen, "dev.node=SKIP;") != NULL);
    CHECK(strstr(seen, "dev.blob=[S,x 5 B] 0102030405;") != NULL);
    CHECK(inflights == 5 && st.skipped == 2 && st.read == 5);
    /* max_oids bound */
    hw_sysctl_walk(&MOCK, NULL, NULL, 3, 0, NULL, NULL, &st);
    CHECK(st.visited == 3 && st.stopped == 1);

    char m[] = "mac 00:1a:2B:3c:4d:5e ip 10.0.0.1, v 1.2.3 x1.2.3.4 end";
    hw_mask_text(m);
    CHECK(!strcmp(m, "mac xx:xx:xx:xx:xx:xx ip xx.x.x.x, v 1.2.3 x1.2.3.4 end"));
    CHECK(hw_name_sensitive("kern.hostuuid") && hw_name_sensitive("hw.SerialNumber") && hw_name_sensitive("dev.ether.0.macaddr"));
    CHECK(!hw_name_sensitive("hw.ncpu") && !hw_name_sensitive("dev.cpu.0.temperature"));
    CHECK(hw_sysctl_skip_builtin("kern.proc.pid.1") && hw_sysctl_skip_builtin("debug.x") && !hw_sysctl_skip_builtin("hw.ncpu"));
    char v[64]; unsigned char u16[4] = { 1, 0, 2, 0 };
    CHECK(!strcmp(hw_sysctl_format(11, "", u16, 4, v, sizeof v), "1 2"));
    CHECK(!strcmp(hw_sysctl_format(3, "", "a\x01" "b", 4, v, sizeof v), "a.b"));
    CHECK(!strcmp(hw_sysctl_type_name(2), "int"));

    /* timeout wrapper */
    jbuf_t o; jb_init(&o); int rc = -1;
    CHECK(task_run_timeout(slow, NULL, 200, &o, &rc) == 1);
    jb_free(&o);

    /* crash marker of a previous run -> skip list */
    mkdir("run-data", 0755); mkdir("run-data/hwtest", 0755); mkdir("run-data/hwtest/probe-hw", 0755);
    unlink("run-data/hwtest/probe-hw/skip.txt");
    FILE *f = fopen("run-data/hwtest/probe-hw/inflight.txt", "w"); fputs("sceKernelGetSocClock\n", f); fclose(f);
    hw_init("run-data/hwtest");
    CHECK(hw_skipped("sceKernelGetSocClock"));
    CHECK(hw_call_begin("sceKernelGetSocClock") == 1);
    CHECK(hw_call_begin("other") == 0);
    struct stat sb; CHECK(stat("run-data/hwtest/probe-hw/inflight.txt", &sb) == 0);
    hw_call_end(); CHECK(stat("run-data/hwtest/probe-hw/inflight.txt", &sb) != 0);
    jbuf_t r; jb_init(&r); hw_report_json(&r);
    CHECK(json_valid(r.buf, r.len) && strstr(r.buf, "\"crashed_last\":\"sceKernelGetSocClock\"") && strstr(r.buf, "\"NOT_RUN\""));
    jb_free(&r);
    CHECK(hw_step_index("H2") == 1 && hw_step_index("Z9") == -1);

    /* real walk of the host tree (macOS/FreeBSD both support {0,2}) */
    int n = 0;
    hw_sysctl_walk(&hw_sysctl_real, hw_sysctl_skip_builtin, NULL, 50000, 0, realcb, &n, &st);
    CHECK(n > 100 && st.read > 50);
    long long nc = 0; CHECK(!hw_sysctl_num("hw.ncpu", &nc) && nc > 0);

    if (fails) { fprintf(stderr, "test_hw: %d failures\n", fails); return 1; }
    printf("test_hw OK (host walk: %d oids)\n", n);
    return 0;
}
