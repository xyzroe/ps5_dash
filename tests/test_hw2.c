/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host unit tests of HW probe round 2: decoders (power rails, fan, clocks, sw version, BCD fw, title id, raw mask),
   CPU load from idle threads, FPS arithmetic, sample ring + CSV, steps over mock sensors, skip of a crashed call in
   steps and in the live sampler, hung-call bookkeeping. Fixture values follow ps-export-bridge's notes. */
#include "../src/probe/hw.h"
#include "../src/probe/hw_live.h"
#include "../src/core/json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* mock threads: two samples 1 s apart; lane L idle grows by (1 - load_L) s */
static int tname(void *x, uint32_t tid, char *nm) {
    (void)x;
    if (tid == 213) snprintf(nm, 64, "SceIdleCpuRv");
    else if (tid >= 200 && tid < 216) snprintf(nm, 64, "SceIdleCpu%u", tid - 200);
    else if (tid == 300) snprintf(nm, 64, "SceIdleCpu13");      /* lane 13 is only "Rv" */
    else snprintf(nm, 64, "SceShellCore");
    return 0;
}
static int mock_fan_calls;
static int bad_fan(uint16_t *d) { mock_fan_calls++; *d = 2000; return 0; }   /* > 1024: invalid */

int main(void) {
    /* fan */
    CHECK(hw_fan_ratio(0) == 0.0 && hw_fan_ratio(512) == 0.5 && hw_fan_ratio(1024) == 1.0 && hw_fan_ratio(1025) < 0);
    /* power: rail 0 96 W @ 0.875 V (game), rail 1 zero, rail 2 implausible voltage */
    uint32_t w[32] = { 96000, 875, 109714, 0, 0, 0, 5000, 5000, 1000, 1400, 1100, 1272 };
    hw_power_t p;
    CHECK(hw_power_decode(w, 32, &p) == 2);
    CHECK(p.valid[0] && !p.valid[1] && !p.valid[2] && p.valid[3]);
    CHECK(p.total_w > 97.39 && p.total_w < 97.41);
    CHECK(hw_power_decode(w, 10, &p) == 0);
    CHECK(!strcmp(hw_rail_names[0], "gpu_core") && !strcmp(hw_rail_names[7], "memory_ch67"));
    /* clocks */
    CHECK(!strcmp(hw_soc_domain_name(20), "gpu") && !strcmp(hw_soc_domain_name(23), "memory") && !*hw_soc_domain_name(1));
    CHECK(hw_mhz_ok(2150) && !hw_mhz_ok(0) && !hw_mhz_ok(10001));
    /* sw version block + kernel fw */
    unsigned char blk[0x28] = { 0x28, 0, 0, 0, 1, 2, 3, 4, '1', '2', '.', '6', '0', '0', 0 };
    char s[40]; hw_swver_decode(blk, sizeof blk, s, sizeof s); CHECK(!strcmp(s, "12.600"));
    hw_swver_decode(blk, 4, s, sizeof s); CHECK(!*s);
    hw_fw_bcd(0x13600007u, s, sizeof s); CHECK(!strcmp(s, "13.60"));
    hw_fw_bcd(0x09000001u, s, sizeof s); CHECK(!strcmp(s, "9.00"));
    /* title id */
    CHECK(hw_title_id_ok("PPSA38500") && hw_title_id_ok("CUSA00001") && !hw_title_id_ok("ppsa38500") && !hw_title_id_ok("PPSA3850x"));
    /* raw mask: printable runs >= 5 */
    unsigned char raw[] = { 'A', 'B', 'C', 'D', 'E', 'F', 0, 'x', 'y', 1, 'S', 'N', '1', '2', '3', '4', 0 };
    hw_raw_mask(raw, sizeof raw);
    CHECK(!memcmp(raw, "******", 6) && raw[7] == 'x' && raw[8] == 'y' && !memcmp(raw + 10, "******", 6));

    /* idle lanes */
    CHECK(hw_idle_lane("SceIdleCpu0") == 0 && hw_idle_lane("SceIdleCpu15") == 15 && hw_idle_lane("SceIdleCpuRv") == 13);
    CHECK(hw_idle_lane("SceIdleCpu13") == -1 && hw_idle_lane("SceIdleCpu16") == -1 && hw_idle_lane("SceIdleCpu1x") == -1);
    /* load: two samples */
    hw_thread_time_t t[20]; memset(t, 0, sizeof t);
    hw_load_state_t ls; memset(&ls, 0, sizeof ls);
    for (int l = 0; l < 16; l++) { t[l].tid = 200 + (uint32_t)l; t[l].ss = 100; }
    t[16].tid = 300; t[17].tid = 999;
    CHECK(hw_load_update(&ls, t, 18, 10.0, tname, NULL) == 0);          /* first sample: no figure */
    CHECK(ls.tid[13] == 213 && ls.tid[0] == 200);
    for (int l = 0; l < 16; l++) { t[l].ss = 100 + (l < 8 ? 0 : 1); t[l].sus = l < 8 ? 250000 : 0; }   /* lanes 0..7: 75% load, 8..15: 0% */
    CHECK(hw_load_update(&ls, t, 18, 11.0, tname, NULL) == 16);
    CHECK(ls.load[0] > 0.74 && ls.load[0] < 0.76 && ls.load[15] < 0.01);
    double avg = hw_load_avg(&ls); CHECK(avg > 0.37 && avg < 0.38);
    /* lane disappears -> its tid forgotten, no figure */
    CHECK(hw_load_update(&ls, t + 1, 15, 12.0, tname, NULL) == 15 && !ls.have[0] && ls.tid[0] == 0);
    CHECK(hw_load_update(&ls, t, 16, 12.2, tname, NULL) == 0);        /* < 0.5 s since last: no figure */

    /* FPS */
    CHECK(hw_fps_calc(1000, 1.0, 1060, 2.0) == 60.0);
    CHECK(hw_fps_calc(0, 0, 60, 2.0) < 0 && hw_fps_calc(100, 1.0, 50, 2.0) < 0 && hw_fps_calc(0, 1.0, 1000, 2.0) < 0);

    /* ring + CSV */
    hw_sample_t a; hw_sample_clear(&a);
    a.t = 1700000000; a.cpu_c = 55; a.soc_c[0] = 60; a.fan = 0.4; a.power_w = 97.4; a.gpu_mhz = 2150; a.load = 0.375; a.core[0] = 0.75;
    char h[1024], r[1024];
    hw_csv_header(h, sizeof h);
    CHECK(!strncmp(h, "unix_time,cpu_c,soc0_c", 22) && strstr(h, ",core15_pct\n"));
    hw_csv_row(&a, r, sizeof r);
    CHECK(!strncmp(r, "1700000000,55,60,,,,40.0,97.40,,2150,,37.5,,75.0,", 49));
    int commas_h = 0, commas_r = 0;
    for (char *q = h; *q; q++) commas_h += *q == ',';
    for (char *q = r; *q; q++) commas_r += *q == ',';
    CHECK(commas_h == commas_r);
    char tiny[16]; size_t tn = hw_csv_row(&a, tiny, sizeof tiny); CHECK(tn < sizeof tiny && strlen(tiny) == tn);
    for (int i = 0; i < HW_RING + 5; i++) { a.t = i; hw_ring_push(&a); }
    hw_sample_t g;
    CHECK(hw_ring_count() == HW_RING && hw_ring_seq() == HW_RING + 5);
    CHECK(!hw_ring_get(0, &g) && g.t == 5 && hw_ring_get(HW_RING, &g) != 0);
    jbuf_t j; jb_init(&j); hw_sample_json(&j, &a);
    CHECK(json_valid(j.buf, j.len) && strstr(j.buf, "\"gpu_mhz\":2150") && strstr(j.buf, "\"soc_c\":[60,null"));
    jb_free(&j);

    /* steps over host mock sensors (hw_sce2.c) */
    mkdir("run-data", 0755); mkdir("run-data/hw2test", 0755); mkdir("run-data/hw2test/probe-hw", 0755);
    unlink("run-data/hw2test/probe-hw/skip.txt");
    FILE *f = fopen("run-data/hw2test/probe-hw/inflight.txt", "w"); fputs("sceKernelGetSocSensorTemperature(3)\n", f); fclose(f);
    hw_init("run-data/hw2test");
    int (*steps[])(jbuf_t *) = { hw_step_temps, hw_step_fan, hw_step_power, hw_step_clocks, hw_step_cpuload,
                                 hw_step_sysinfo, hw_step_mem2, hw_step_icc, hw_step_procs2 };
    for (int i = 0; i < 9; i++) {
        jb_init(&j); int st = steps[i](&j);
        if (st != HW_PASS || !json_valid(j.buf, j.len)) fprintf(stderr, "step %d: %d %s\n", i, st, j.buf);
        CHECK(st == HW_PASS && json_valid(j.buf, j.len));
        if (i == 0) CHECK(strstr(j.buf, "\"sensor\":3,\"sceKernelGetSocSensorTemperature(3)\":{\"skipped\":\"crashed before\"}") != NULL);
        if (i == 2) CHECK(strstr(j.buf, "\"name\":\"gpu_core\"") && strstr(j.buf, "\"p_eq_vi\":true") && !strstr(j.buf, "\"p_eq_vi\":false"));
        if (i == 3) CHECK(strstr(j.buf, "\"gpu_mhz\":2150") != NULL);
        if (i == 4) CHECK(strstr(j.buf, "\"lanes_pct\"") != NULL);
        jb_free(&j);
    }
    /* live sample: crashed call skipped, invalid fan omitted, others present */
    hw_sample_t ls1; hw_load_state_t lst; memset(&lst, 0, sizeof lst); uint64_t fp = 0; double fa = 0;
    hw_live_sample(&ls1, &lst, &fp, &fa);
    CHECK(HW_TEMP_OK(ls1.cpu_c) && ls1.soc_c[3] == -1000 && HW_TEMP_OK(ls1.soc_c[0]) && ls1.gpu_mhz == 2150 && ls1.power_w > 0);
    hw_sensor_ops_t mo = *hw_sensor_ops; mo.fan = bad_fan;
    const hw_sensor_ops_t *keep = hw_sensor_ops; hw_sensor_ops = &mo;
    hw_live_sample(&ls1, &lst, &fp, &fa);
    CHECK(mock_fan_calls == 1 && ls1.fan < 0);
    hw_skip_add("live:sceKernelGetCurrentFanDuty");
    hw_live_sample(&ls1, &lst, &fp, &fa);
    CHECK(mock_fan_calls == 1);                               /* skipped after a live crash */
    hw_sensor_ops = keep;
    /* call bookkeeping: current call visible while in flight */
    char cur[64];
    CHECK(hw_call_begin("probe-x") == 0); hw_call_current(cur, sizeof cur); CHECK(!strcmp(cur, "probe-x"));
    hw_call_end(); hw_call_current(cur, sizeof cur); CHECK(!*cur);
    CHECK(hw_step_index("H16") >= 0 && hw_step_index("X5") >= 0);
    jb_init(&j); hw_report_json(&j);
    CHECK(json_valid(j.buf, j.len) && strstr(j.buf, "\"schema\":2") && strstr(j.buf, "\"live\":{"));
    jb_free(&j);

    if (fails) { fprintf(stderr, "test_hw2: %d failures\n", fails); return 1; }
    printf("test_hw2 OK\n");
    return 0;
}
