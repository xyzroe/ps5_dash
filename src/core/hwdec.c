/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "hwdec.h"
#include <stdio.h>
#include <string.h>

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

/* ---- processes, clocks, versions ---- */
double hw_cpu_share(double run_s, double wall_s, int ncpu) {
    if (run_s < 0 || wall_s < 0.2 || ncpu <= 0) return -1.0;
    double v = 100.0 * run_s / (wall_s * ncpu);
    return v > 100 ? 100 : v;
}
int hw_proc_is_idle(const char *nm) { return !strcmp(nm, "idle") || !strcmp(nm, "SceIdleCpuRv"); }
const char *hw_soc_domain_name(int d) {
    return d == HW_SOC_GPU ? "gpu" : d == HW_SOC_MEM ? "memory" : d == HW_SOC_FABRIC ? "fabric" : "";
}
int hw_mhz_ok(long mhz) { return mhz > 0 && mhz <= 10000; }

void hw_fw_bcd(uint32_t fw, char *out, size_t cap) {
    if (!fw) { snprintf(out, cap, "%s", ""); return; }
    snprintf(out, cap, "%x.%02x", (fw >> 24) & 0xff, (fw >> 16) & 0xff);
}
int hw_title_id_ok(const char *s) {
    for (int i = 0; i < 4; i++) if (s[i] < 'A' || s[i] > 'Z') return 0;
    for (int i = 4; i < 9; i++) if (s[i] < '0' || s[i] > '9') return 0;
    return 1;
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
