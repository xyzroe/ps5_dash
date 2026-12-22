/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Probe-only decoders, FPS arithmetic, sample ring and CSV (portable, host-tested). Methods: docs/HW-SOURCES.md. */
#include "hw_live.h"
#include <stdio.h>
#include <string.h>
#include <pthread.h>

/* ---- network / processes / mounts ---- */
int hw_ifdata_decode(const void *raw, size_t n, hw_ifcnt_t *o) {
    if (n < 104) return -1;
    uint64_t v[7];
    memcpy(v, (const unsigned char *)raw + 48, sizeof v);
    o->rx_packets = v[0]; o->rx_errors = v[1]; o->tx_packets = v[2]; o->tx_errors = v[3]; o->collisions = v[4];
    o->rx_bytes = v[5]; o->tx_bytes = v[6];
    return 0;
}
int hw_mount_useful(const char *on, const char *fs) {
    static const char *bad[] = { "nullfs", "devfs", "tmpfs", "procfs", "fdescfs", NULL };
    for (int i = 0; bad[i]; i++) if (!strcmp(fs, bad[i])) return 0;
    return strncmp(on, "/mnt/sandbox/", 13) != 0;
}

void hw_swver_decode(const unsigned char *blk, size_t n, char *out, size_t cap) {
    if (!cap) return;
    out[0] = 0;
    if (n <= 8) return;
    size_t i = 0;
    for (; 8 + i < n && i + 1 < cap && blk[8 + i] >= 32 && blk[8 + i] < 127; i++) out[i] = (char)blk[8 + i];
    out[i] = 0;
}
void hw_raw_mask(unsigned char *b, size_t n) {
    size_t i = 0;
    while (i < n) {
        size_t k = i;
        while (k < n && b[k] >= 32 && b[k] < 127) k++;
        if (k - i >= 5) memset(b + i, '*', k - i);
        i = k + 1;
    }
}

double hw_fps_calc(uint64_t prev, double prev_at, uint64_t cur, double at) {
    if (prev_at <= 0 || cur < prev || at - prev_at <= 0.5) return -1.0;
    double f = (double)(cur - prev) / (at - prev_at);
    return f <= HW_FPS_MAX ? f : -1.0;
}

/* ---- samples / ring / CSV ---- */
void hw_sample_clear(hw_sample_t *s) {
    memset(s, 0, sizeof *s);
    s->cpu_c = -1000;
    for (int i = 0; i < 16; i++) s->soc_c[i] = -1000;
    s->fan = s->power_w = s->gpu_w = s->load = s->fps = -1;
    for (int i = 0; i < HW_LANES; i++) s->core[i] = -1;
}
static hw_sample_t g_ring[HW_RING];
static int g_head, g_cnt;
static unsigned long g_seq;
static pthread_mutex_t g_rmu = PTHREAD_MUTEX_INITIALIZER;
void hw_ring_push(const hw_sample_t *s) {
    pthread_mutex_lock(&g_rmu);
    g_ring[g_head] = *s; g_head = (g_head + 1) % HW_RING;
    if (g_cnt < HW_RING) g_cnt++;
    g_seq++;
    pthread_mutex_unlock(&g_rmu);
}
int hw_ring_get(int i, hw_sample_t *out) {
    pthread_mutex_lock(&g_rmu);
    int ok = i >= 0 && i < g_cnt;
    if (ok) *out = g_ring[(g_head - g_cnt + i + HW_RING) % HW_RING];
    pthread_mutex_unlock(&g_rmu);
    return ok ? 0 : -1;
}
int hw_ring_count(void) { pthread_mutex_lock(&g_rmu); int n = g_cnt; pthread_mutex_unlock(&g_rmu); return n; }
unsigned long hw_ring_seq(void) { pthread_mutex_lock(&g_rmu); unsigned long n = g_seq; pthread_mutex_unlock(&g_rmu); return n; }

size_t hw_csv_header(char *o, size_t cap) {
    size_t n = (size_t)snprintf(o, cap, "unix_time,cpu_c,soc0_c,soc1_c,soc2_c,soc3_c,fan_pct,power_w,gpu_w,gpu_mhz,cpu_mhz,cpu_load_pct,fps");
    for (int i = 0; i < HW_LANES && n < cap; i++) n += (size_t)snprintf(o + n, cap - n, ",core%d_pct", i);
    if (n < cap) n += (size_t)snprintf(o + n, cap - n, "\n");
    return n < cap ? n : cap - 1;
}
static size_t cell_d(char *o, size_t cap, double v, double mul, const char *f) {
    return v < 0 ? (size_t)snprintf(o, cap, ",") : (size_t)snprintf(o, cap, f, v * mul);
}
size_t hw_csv_row(const hw_sample_t *s, char *o, size_t cap) {
    size_t n = (size_t)snprintf(o, cap, "%.0f", s->t);
#define ADD(expr) do { if (n < cap) n += (expr); } while (0)
#define TEMP(v) ADD(HW_TEMP_OK(v) ? (size_t)snprintf(o + n, cap - n, ",%d", v) : (size_t)snprintf(o + n, cap - n, ","))
    TEMP(s->cpu_c);
    for (int i = 0; i < 4; i++) TEMP(s->soc_c[i]);
    ADD(cell_d(o + n, cap - n, s->fan, 100, ",%.1f"));
    ADD(cell_d(o + n, cap - n, s->power_w, 1, ",%.2f"));
    ADD(cell_d(o + n, cap - n, s->gpu_w, 1, ",%.2f"));
    ADD(s->gpu_mhz ? (size_t)snprintf(o + n, cap - n, ",%d", s->gpu_mhz) : (size_t)snprintf(o + n, cap - n, ","));
    ADD(s->cpu_mhz ? (size_t)snprintf(o + n, cap - n, ",%d", s->cpu_mhz) : (size_t)snprintf(o + n, cap - n, ","));
    ADD(cell_d(o + n, cap - n, s->load, 100, ",%.1f"));
    ADD(cell_d(o + n, cap - n, s->fps, 1, ",%.1f"));
    for (int i = 0; i < HW_LANES; i++) ADD(cell_d(o + n, cap - n, s->core[i], 100, ",%.1f"));
    ADD((size_t)snprintf(o + n, cap - n, "\n"));
#undef TEMP
#undef ADD
    return n < cap ? n : cap - 1;
}
static void kv_d(jbuf_t *j, const char *k, double v, const char *f) {
    if (v < 0) return;
    jb_key(j, k); jb_printf(j, f, v); j->need_comma = 1;
}
void hw_sample_json(jbuf_t *j, const hw_sample_t *s) {
    jb_obj_begin(j);
    jb_key(j, "t"); jb_printf(j, "%.0f", s->t); j->need_comma = 1;
    if (HW_TEMP_OK(s->cpu_c)) jb_kv_int(j, "cpu_c", s->cpu_c);
    jb_key(j, "soc_c"); jb_arr_begin(j);
    for (int i = 0; i < 16; i++) { jb_val_comma(j); if (HW_TEMP_OK(s->soc_c[i])) jb_printf(j, "%d", s->soc_c[i]); else jb_puts(j, "null"); }
    jb_arr_end(j);
    kv_d(j, "fan", s->fan, "%.4f"); kv_d(j, "power_w", s->power_w, "%.2f"); kv_d(j, "gpu_w", s->gpu_w, "%.2f");
    if (s->gpu_mhz) jb_kv_int(j, "gpu_mhz", s->gpu_mhz);
    if (s->cpu_mhz) jb_kv_int(j, "cpu_mhz", s->cpu_mhz);
    kv_d(j, "load", s->load, "%.3f"); kv_d(j, "fps", s->fps, "%.1f");
    jb_key(j, "core"); jb_arr_begin(j);
    for (int i = 0; i < HW_LANES; i++) { jb_val_comma(j); if (s->core[i] >= 0) jb_printf(j, "%.3f", s->core[i]); else jb_puts(j, "null"); }
    jb_arr_end(j);
    jb_obj_end(j);
}
