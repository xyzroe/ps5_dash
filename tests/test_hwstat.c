/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host unit tests of the PS5 status collector (hwstat.c) with mock sensors and a mock clock: values and formulas of the
   12.60 run (docs/HW-FINDINGS.md, docs/hw/hw-response.sample.json), ranges, pending -> ok -> stale, one / two errors,
   crash marker, skip list, verified-calls list, CPU window, rest mode, process shares, masking, changed groups, cost. */
#include "../src/core/hwstat.h"
#include "../src/core/jsonp.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ---- mock console ---- */
static double T = 1000, WALL = 1.7e9;
static int cpu_c = 45, cpu_rc, fan_duty = 190, soc_rc, calls, ncalls_temp, title_rc, disk_rc, swap_rc, nthreads = 17, nproc = 3;
static const char *model_s = "CFI-1216A 01X", *game_name = "eboot.bin";
static uint32_t pw[28] = { 24100, 888, 27027, 5600, 1048, 5344, 40100, 887, 45096, 11400, 1041, 10951 };
static int f_ct(int *c) { calls++; ncalls_temp++; *c = cpu_c; return cpu_rc; }
static int f_st(int i, int *c) { static const int v[16] = { 38, 41, 42, 43, 43, 42, 43, 44, 42, 41, 42, 41, 41, 42, 41, 0 }; calls++; *c = v[i]; return soc_rc; }
static int f_fan(uint16_t *d) { calls++; *d = (uint16_t)fan_duty; return 0; }
static int f_pow(uint32_t *w) { calls++; memcpy(w, pw, sizeof pw); return 0; }
static int f_sc(uint32_t *m) { calls++; m[HW_SOC_GPU] = 1800; return 0; }
static int f_cc(int *m) { calls++; for (int i = 0; i < 8; i++) m[i] = i < 4 ? 3200 : 800; return 0; }
static int f_cu(hw_thread_time_t *t, int *n) {      /* lane L idles 50 % + 2 % * L */
    calls++;
    for (int i = 0; i < nthreads; i++) { memset(&t[i], 0, sizeof t[i]); t[i].tid = 5000 + (uint32_t)i; }
    for (int l = 0; l < 16; l++) { double s = T * (0.5 + 0.02 * l); t[l].tid = 100 + (uint32_t)l; t[l].ss = (int64_t)s; t[l].sus = (int64_t)((s - floor(s)) * 1e6); }
    *n = nthreads; return 0;
}
static int nnames;
static int f_tn(void *x, uint32_t tid, char *nm) {
    (void)x; nnames++;
    if (tid == 113) strcpy(nm, "SceIdleCpuRv"); else if (tid >= 100 && tid < 116) snprintf(nm, 64, "SceIdleCpu%u", tid - 100); else strcpy(nm, "other");
    return 0;
}
static const hw_sensor_ops_t sens = { f_ct, f_st, f_fan, f_pow, f_sc, f_cc, f_cu, f_tn, NULL };
static int f_model(char *o) { snprintf(o, 64, "%s", model_s); return 0; }
static int f_fw(char *o, size_t c) { hw_fw_bcd(0x12600001u, o, c); return 0; }
static int f_up(double *s) { *s = 1080; return 0; }
static int f_b(uint32_t *w) { w[1] = 500; w[2] = 499; return 0; }
static int f_o(uint32_t *w) { w[2] = 3600000; return 0; }
static int f_sw(double *t, double *a) { *t = 11055136768.0; *a = 11055136768.0 - 4e8; return swap_rc; }
static int f_pr(hwstat_proc_t *v, int max, int *n) {
    calls++;
    static const double share[] = { 11, 3.552, 0.288 };
    const char *nm[] = { "idle", game_name, "Sce\001Shell" };
    int k = 0;
    for (; k < nproc && k < max; k++) {
        v[k].pid = 10 + k; snprintf(v[k].name, sizeof v[k].name, "%s", k < 3 ? nm[k] : "filler");
        v[k].run_us = k < 3 ? (uint64_t)(T * share[k] * 1e6) : 0; v[k].rss = k == 1 ? 6100000000ull : 1000;
    }
    *n = k; return 0;
}
static int f_ti(int pid, char *t) { CHECK(pid == 11); strcpy(t, "PPSA01234"); return title_rc; }
static int f_dk(const char *p, const char *par, double *t, double *a) {
    if (!strcmp(p, "/user")) { CHECK(!par); *t = 673.9e9; *a = 263.8e9; return disk_rc; }
    CHECK(par && !strcmp(par, "/mnt"));
    if (!strcmp(p, "/mnt/ext0")) { *t = 3.99e12; *a = 3.05e12; return 0; }
    return !strcmp(p, "/mnt/usb3") ? -1 : 1;
}
static double f_m(void) { return T; }
static double f_w(void) { return WALL; }
static const hwstat_ops_t ops = { &sens, f_model, f_fw, f_up, f_b, f_o, f_sw, f_pr, f_ti, f_dk, f_m, f_w };
static void step(double s) { T += s; WALL += s; }

static char *D;
static const char *snap(void) { free(D); D = hwstat_snapshot(); CHECK(D && json_valid(D, strlen(D)) && strlen(D) <= 4096); return D; }
/* one member of a group as text */
static const char *g(const char *grp, const char *key) {
    static char out[4][600]; static int k; char *o = out[k = (k + 1) % 4];
    snap();
    jnode_t *r = jp_parse(D, strlen(D), NULL, 0);
    const jnode_t *n = jp_get(jp_get(jp_get(r, "groups"), grp), key);
    if (!n) strcpy(o, "-");
    else if (n->t == JN_NUM) snprintf(o, 600, "%.12g", n->n);
    else { jbuf_t j; jb_init(&j); jp_write(&j, n); snprintf(o, 600, "%s", j.buf); jb_free(&j); }
    jp_free(r);
    return o;
}
#define IS(grp, key, want) do { const char *v_ = g(grp, key); if (strcmp(v_, want)) { fprintf(stderr, "FAIL %s:%d %s.%s = %s, wanted %s\n", __FILE__, __LINE__, grp, key, v_, want); fails++; } } while (0)
static volatile int quit;
static void fresh(void) { hwstat_init("run-hwstat", "test", &quit); hwstat_poll_begin(); }
static void wr(const char *f, const char *s) { FILE *h = fopen(f, "w"); if (h) { fputs(s, h); fclose(h); } }

int main(void) {
    char dir[] = "/tmp/ps5dash-hwstat-XXXXXX";
    if (!mkdtemp(dir) || chdir(dir)) return 2;
    mkdir("run-hwstat", 0755);
    hwstat_ops = &ops;
    pw[26] = pw[6] + pw[9];

    /* nothing is read before the first poll */
    fresh();
    CHECK(calls == 0);
    IS("temps", "status", "\"pending\""); IS("system", "status", "\"pending\""); IS("temps", "cpu_c", "-");
    /* first poll: everything except the CPU load */
    hwstat_poll(0);
    IS("temps", "status", "\"ok\""); IS("temps", "cpu_c", "45"); IS("temps", "soc_max_c", "44");
    IS("temps", "soc_c", "[38,41,42,43,43,42,43,44,42,41,42,41,41,42,41,null]");
    IS("cooling", "fan_pct", "18.6"); IS("power", "soc_w", "29.7"); IS("power", "soc_peak_w", "51.5");
    IS("clocks", "gpu_mhz", "1800"); IS("clocks", "cpu_mhz", "3200"); IS("clocks", "cores_mhz", "[3200,3200,3200,3200,800,800,800,800]");
    IS("cpu", "status", "\"pending\"");
    IS("memory", "game_bytes", "6100000000"); IS("memory", "swap_used", "400000000"); IS("memory", "swap_total", "11055136768");
    IS("game", "title_id", "\"PPSA01234\""); IS("game", "cpu_pct", "null"); IS("game", "processes", "3"); IS("game", "top", "[]");
    IS("system", "model", "\"CFI-1216A\""); IS("system", "fw", "\"12.60\""); IS("system", "boots", "500"); IS("system", "on_s", "3600000");
    CHECK(strstr(g("storage", "disks"), "\"id\":\"internal\"") && strstr(g("storage", "disks"), "\"id\":\"ext0\"") && !strstr(g("storage", "disks"), "usb"));
    free(hwstat_changes());
    step(3); hwstat_poll(1);
    IS("cpu", "status", "\"ok\""); IS("cpu", "load_pct", "35");
    CHECK(strstr(g("cpu", "lanes_pct"), "[50,48,46,"));
    IS("game", "cpu_pct", "22.2");                                       /* 3.552 of 16 lanes */
    CHECK(strstr(snap(), "\"top\":[{\"name\":\"eboot.bin\",\"cpu_pct\":22.2},{\"name\":\"Sce?Shell\",\"cpu_pct\":1.8}]"));   /* idle left out */
    IS("system", "uptime_s", "1083");
    CHECK(nnames == 16);
    char *ch = hwstat_changes();                                         /* only what changed: cpu and game */
    CHECK(ch && strstr(ch, "\"cpu\":") && strstr(ch, "\"game\":") && !strstr(ch, "\"temps\":") && !strstr(ch, "\"system\":"));
    free(ch);
    cpu_c = 46; step(3); hwstat_poll(2); ch = hwstat_changes();
    CHECK(ch && strstr(ch, "\"temps\":") && !strstr(ch, "\"power\":") && json_valid(ch, strlen(ch))); free(ch);
    CHECK(nnames == 16);                                                 /* names are looked up once */
    /* no polls: the figures get old, group by group */
    step(8); IS("temps", "status", "\"ok\""); step(2); IS("temps", "status", "\"stale\""); IS("temps", "cpu_c", "46"); IS("game", "status", "\"ok\"");
    step(30); IS("game", "status", "\"stale\""); IS("storage", "status", "\"ok\""); IS("system", "status", "\"ok\"");
    /* after the gap: the CPU base is dropped, never an average over the pause */
    hwstat_poll(3); IS("cpu", "status", "\"pending\""); IS("temps", "status", "\"ok\"");
    step(3); hwstat_poll(4); IS("cpu", "load_pct", "35");
    /* rest mode: the wall clock ran on while the monotonic clock stood still */
    WALL += 3600; step(3); hwstat_poll(5); IS("cpu", "status", "\"pending\""); IS("game", "cpu_pct", "null");
    step(3); hwstat_poll(6); IS("cpu", "status", "\"ok\"");

    /* one error keeps the value, the second drops it and slows the calls down; success brings it back */
    cpu_rc = -5; soc_rc = -5; int c0 = ncalls_temp;
    step(3); hwstat_poll(8); IS("temps", "cpu_c", "46"); IS("temps", "status", "\"ok\"");
    step(3); hwstat_poll(10); IS("temps", "status", "\"unavailable\""); IS("temps", "reason", "\"error\""); IS("temps", "cpu_c", "-");
    IS("power", "status", "\"ok\"");
    for (int i = 0; i < 15; i++) { step(3); hwstat_poll(7); }
    CHECK(ncalls_temp == c0 + 2);
    cpu_rc = 0; step(15); hwstat_poll(8);
    IS("temps", "status", "\"ok\""); IS("temps", "cpu_c", "46"); IS("temps", "soc_max_c", "null"); CHECK(!strncmp(g("temps", "soc_c"), "[null,", 6));
    soc_rc = 0;
    /* ranges */
    fresh(); fan_duty = 2000; cpu_c = 200; pw[26]++; model_s = "XX-SERIAL123"; hwstat_poll(0);
    IS("cooling", "status", "\"unavailable\""); IS("cooling", "reason", "\"range\""); IS("temps", "cpu_c", "null"); IS("temps", "soc_max_c", "44");
    IS("power", "soc_w", "29.7"); IS("power", "soc_peak_w", "null");     /* word 26 is not the sum: other layout */
    IS("system", "model", "null"); IS("system", "fw", "\"12.60\"");
    fan_duty = 190; cpu_c = 45; pw[26]--; model_s = "CFI-1216A 01X";
    /* no game; a suspended game; no way to read the title id */
    fresh(); title_rc = -1; hwstat_poll(0); IS("game", "status", "\"ok\""); IS("game", "title_id", "null"); IS("memory", "game_bytes", "null"); IS("memory", "status", "\"ok\"");
    fresh(); title_rc = HW_RC_MISSING; hwstat_poll(0); IS("game", "status", "\"unavailable\""); IS("game", "reason", "\"missing\"");
    fresh(); game_name = "SceShellUI"; hwstat_poll(0); IS("game", "status", "\"ok\""); IS("game", "title_id", "null");
    game_name = "eboot.bin"; title_rc = 0;
    fresh(); disk_rc = -1; swap_rc = -1; title_rc = -1; hwstat_poll(0); IS("storage", "status", "\"unavailable\""); IS("memory", "reason", "\"error\"");
    disk_rc = swap_rc = title_rc = 0;

    /* verified calls: listed for firmware + version, marker file only around unverified ones */
    fresh(); hwstat_poll(0);
    char b[2048]; FILE *f = fopen("run-hwstat/hw-ok.json", "r"); size_t n = f ? fread(b, 1, sizeof b - 1, f) : 0; b[n] = 0; if (f) fclose(f);
    CHECK(strstr(b, "\"12.60|test\"") && strstr(b, "sceKernelGetCurrentFanDuty") && json_valid(b, n));
    CHECK(access("run-hwstat/hw-inflight.txt", F_OK) != 0);
    /* the previous run ended inside a call: skipped from now on, the rest works; the list survives a restart */
    wr("run-hwstat/hw-inflight.txt", "sceKernelGetCurrentFanDuty");
    fresh(); hwstat_poll(0); IS("cooling", "reason", "\"skipped\""); IS("power", "status", "\"ok\"");
    CHECK(access("run-hwstat/hw-inflight.txt", F_OK) != 0);
    fresh(); hwstat_poll(0); IS("cooling", "status", "\"unavailable\"");
    unlink("run-hwstat/hw-skip.txt"); fresh(); hwstat_poll(0); IS("cooling", "status", "\"ok\"");
    wr("run-hwstat/hw-inflight.txt", "../../etc/passwd\n"); fresh(); CHECK(access("run-hwstat/hw-skip.txt", F_OK) != 0);

    /* volumes: a directory on the parent's volume is not a disk */
    double t = 0, a = 0;
    CHECK(hwstat_statvfs("/", NULL, &t, &a) == 0 && t > 1e9 && a >= 0 && a <= t);
    mkdir("sub", 0755); CHECK(hwstat_statvfs("sub", ".", &t, &a) == 1 && hwstat_statvfs("nope", ".", &t, &a) == 1);

    /* cost of our own part with a console-sized load: 1500 threads, 100 processes */
    nthreads = 1500; nproc = 100;
    fresh(); hwstat_poll(0);
    struct rusage r0, r1; getrusage(RUSAGE_SELF, &r0);
    const int N = 2000;
    for (int i = 1; i <= N; i++) { step(3); hwstat_poll(i); free(hwstat_changes()); }
    getrusage(RUSAGE_SELF, &r1);
    double ms = ((double)(r1.ru_utime.tv_sec - r0.ru_utime.tv_sec) + (double)(r1.ru_stime.tv_sec - r0.ru_stime.tv_sec)) * 1000 / N
              + ((double)(r1.ru_utime.tv_usec - r0.ru_utime.tv_usec) + (double)(r1.ru_stime.tv_usec - r0.ru_stime.tv_usec)) / 1000.0 / N;
    snap();
    printf("hwstat cost (host, mock sensors, 1500 threads, 100 processes): %.3f ms CPU per poll = %.4f %% of one lane; GET /hw %zu bytes\n", ms, ms / 30, strlen(D));
    CHECK(ms < 5);
    if (fails) { fprintf(stderr, "%d FAILED\n", fails); return 1; }
    puts("test_hwstat OK");
    return 0;
}
