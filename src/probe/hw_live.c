/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Decoders, CPU-load / FPS arithmetic, sample ring and CSV (portable, host-tested). Methods: docs/HW-SOURCES.md. */
#include "hw_live.h"
#include <stdio.h>
#include <string.h>
#include <pthread.h>

double hw_fan_ratio(unsigned duty) { return duty > HW_FAN_SCALE ? -1.0 : duty / (double)HW_FAN_SCALE; }

const char *const hw_rail_names[HW_RAILS] = {
    "gpu_core", "gpu_io", "gpu_core_peak", "gpu_io_peak", "memory_ch01", "memory_ch23", "memory_ch45", "memory_ch67" };

/* 8 rails of {mW, mV, mA}; a rail counts when non-zero and plausible (<= 400 W, 3 V, 400 A) */
int hw_power_decode(const uint32_t *w, size_t nwords, hw_power_t *p) {
    memset(p, 0, sizeof *p);
    p->peak_w = -1; p->die_c = p->peak_c = -1000;
    if (nwords < HW_RAILS * 3) return 0;
    for (int r = 0; r < HW_RAILS; r++) {
        uint32_t mw = w[r * 3], mv = w[r * 3 + 1], ma = w[r * 3 + 2];
        p->mw[r] = mw; p->mv[r] = mv; p->ma[r] = ma;
        p->valid[r] = mw <= 400000 && mv <= 3000 && ma <= 400000 && (mw || mv || ma);
        if (p->valid[r]) p->rails++;
    }
    for (int r = 0; r < 2; r++) if (p->valid[r]) p->total_w += p->mw[r] / 1000.0;
    if (p->valid[2] || p->valid[3]) p->peak_w = ((p->valid[2] ? p->mw[2] : 0) + (p->valid[3] ? p->mw[3] : 0)) / 1000.0;
    if (nwords >= 28) {
        if (w[25] >= 1000 && w[25] < 150000) p->die_c = w[25] / 1000.0;
        if (w[27] > 0 && w[27] < 150) p->peak_c = w[27];
    }
    return p->rails;
}

/* ---- ICC counters ---- */
#define ICC_MAX_S (50ULL * 365 * 24 * 3600)
#define ICC_MAX_N 1000000u
static uint64_t u64_at(const uint32_t *w) { return (uint64_t)w[0] | (uint64_t)w[1] << 32; }
int hw_icc_optime(const uint32_t *w, size_t n, uint64_t *s) {
    if (n < 4 || w[0]) return -1;
    uint64_t v = u64_at(w + 2);
    if (!v || v > ICC_MAX_S) return -1;
    *s = v; return 0;
}
static int boots_ok(uint32_t b, uint32_t s) { return b > 0 && b <= ICC_MAX_N && s <= b; }
int hw_icc_boots(const uint32_t *w, size_t n, uint32_t *b, uint32_t *s) {
    if (n < 3 || w[0] || !boots_ok(w[1], w[2])) return -1;
    *b = w[1]; *s = w[2]; return 0;
}
int hw_icc_count(const uint32_t *w, size_t n, hw_icc_count_t *o) {
    if (n < 10 || !boots_ok(w[0], w[3]) || w[1] > ICC_MAX_N || w[4] > ICC_MAX_N) return -1;
    uint64_t on = u64_at(w + 6), rest = u64_at(w + 8);
    if (!on || on > ICC_MAX_S || rest > ICC_MAX_S) return -1;
    o->boots = w[0]; o->rest_in = w[1]; o->shutdowns = w[3]; o->rest_out = w[4]; o->on_s = on; o->rest_s = rest;
    return 0;
}

/* ---- network / processes / mounts ---- */
int hw_ifdata_decode(const void *raw, size_t n, hw_ifcnt_t *o) {
    if (n < 104) return -1;
    uint64_t v[7];
    memcpy(v, (const unsigned char *)raw + 48, sizeof v);
    o->rx_packets = v[0]; o->rx_errors = v[1]; o->tx_packets = v[2]; o->tx_errors = v[3]; o->collisions = v[4];
    o->rx_bytes = v[5]; o->tx_bytes = v[6];
    return 0;
}
double hw_cpu_share(double run_s, double wall_s, int ncpu) {
    if (run_s < 0 || wall_s < 0.2 || ncpu <= 0) return -1.0;
    double v = 100.0 * run_s / (wall_s * ncpu);
    return v > 100 ? 100 : v;
}
int hw_proc_is_idle(const char *nm) { return !strcmp(nm, "idle") || !strcmp(nm, "SceIdleCpuRv"); }
int hw_mount_useful(const char *on, const char *fs) {
    static const char *bad[] = { "nullfs", "devfs", "tmpfs", "procfs", "fdescfs", NULL };
    for (int i = 0; bad[i]; i++) if (!strcmp(fs, bad[i])) return 0;
    return strncmp(on, "/mnt/sandbox/", 13) != 0;
}

const char *hw_soc_domain_name(int d) {
    return d == HW_SOC_GPU ? "gpu" : d == HW_SOC_MEM ? "memory" : d == HW_SOC_FABRIC ? "fabric" : "";
}
int hw_mhz_ok(long mhz) { return mhz > 0 && mhz <= 10000; }

void hw_swver_decode(const unsigned char *blk, size_t n, char *out, size_t cap) {
    if (!cap) return;
    out[0] = 0;
    if (n <= 8) return;
    size_t i = 0;
    for (; 8 + i < n && i + 1 < cap && blk[8 + i] >= 32 && blk[8 + i] < 127; i++) out[i] = (char)blk[8 + i];
    out[i] = 0;
}
void hw_fw_bcd(uint32_t fw, char *out, size_t cap) {
    if (!fw) { snprintf(out, cap, "%s", ""); return; }
    snprintf(out, cap, "%x.%02x", (fw >> 24) & 0xff, (fw >> 16) & 0xff);
}
int hw_title_id_ok(const char *s) {
    for (int i = 0; i < 4; i++) if (s[i] < 'A' || s[i] > 'Z') return 0;
    for (int i = 4; i < 9; i++) if (s[i] < '0' || s[i] > '9') return 0;
    return 1;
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

/* ---- CPU load ---- */
int hw_idle_lane(const char *nm) {
    if (!strcmp(nm, "SceIdleCpuRv")) return 13;
    int lane = -1; char tail = 0;
    if (sscanf(nm, "SceIdleCpu%d%c", &lane, &tail) == 1 && lane >= 0 && lane < HW_LANES && lane != 13) return lane;
    return -1;
}
static double run_s(const hw_thread_time_t *t) { return (double)(t->us + t->ss) + (double)(t->uus + t->sus) / 1e6; }

int hw_load_update(hw_load_state_t *s, const hw_thread_time_t *t, int n, double at, hw_tname_fn nm, void *ctx) {
    double idle[HW_LANES]; int found[HW_LANES];
    memset(found, 0, sizeof found);
    for (int i = 0; i < n; i++) {
        int lane = -1;
        for (int l = 0; l < HW_LANES; l++) if (s->tid[l] && s->tid[l] == t[i].tid) { lane = l; break; }
        if (lane < 0) {
            int all = 1;
            for (int l = 0; l < HW_LANES; l++) all &= s->tid[l] != 0;
            if (all || !nm) continue;
            char name[64]; memset(name, 0, sizeof name);
            if (nm(ctx, t[i].tid, name)) continue;
            name[63] = 0;
            lane = hw_idle_lane(name);
            if (lane < 0 || s->tid[lane]) continue;
            s->tid[lane] = t[i].tid;
        }
        idle[lane] = run_s(&t[i]); found[lane] = 1;
    }
    s->lanes = 0;
    double wall = at - s->last_at;
    for (int l = 0; l < HW_LANES; l++) {
        s->have[l] = s->last_at > 0 && found[l] && s->have_last[l] && wall > 0.5;
        if (s->have[l]) {
            double v = 1.0 - (idle[l] - s->last_idle[l]) / wall;
            s->load[l] = v < 0 ? 0 : v > 1 ? 1 : v;
            s->lanes++;
        }
        s->have_last[l] = found[l];
        if (found[l]) s->last_idle[l] = idle[l]; else s->tid[l] = 0;
    }
    s->last_at = at;
    return s->lanes;
}
double hw_load_avg(const hw_load_state_t *s) {
    double a = 0; int n = 0;
    for (int l = 0; l < HW_LANES; l++) if (s->have[l]) { a += s->load[l]; n++; }
    return n ? a / n : -1.0;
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
