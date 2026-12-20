/* SPDX-License-Identifier: GPL-3.0-or-later */
/* sce* sensors resolved at run time (ps5_dsym; nothing is linked, no new imports). Every call: symbol check,
   crash marker on disk before the call, over-sized zeroed out-buffers. Serial numbers / PSID are never queried.
   Host build: fixtures marked "fixture":true. */
#include "hw.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#ifdef __PROSPERO__
#include "../ps5/ps5util.h"
static void *ksym(const char *name) {
    static const char *libs[] = { "libkernel_sys.sprx", "libkernel.sprx", "libkernel_web.sprx", NULL };
    for (int i = 0; libs[i]; i++) { void *p = ps5_dsym(libs[i], name, 0); if (p) return p; }
    return NULL;
}
#endif

/* key: {"rc":..,"value":..} / {"missing":true} / {"skipped":"crashed before"} */
static void words(jbuf_t *j, const uint32_t *w, int n) {
    while (n > 0 && !w[n - 1]) n--;
    jb_key(j, "u32"); jb_arr_begin(j);
    for (int i = 0; i < n; i++) { jb_val_comma(j); jb_printf(j, "%u", w[i]); }
    jb_arr_end(j);
}

#ifdef __PROSPERO__
#define BEGIN(fnname, type, var) \
    __typeof__(type) var = (type)ksym(fnname); \
    jb_key(j, fnname); jb_obj_begin(j); \
    if (!var) { jb_kv_bool(j, "missing", 1); jb_obj_end(j); } \
    else if (hw_call_begin(fnname)) { jb_kv_str(j, "skipped", "crashed before"); jb_obj_end(j); } \
    else
#define END() hw_call_end(); jb_obj_end(j)

int hw_step_sce_basic(jbuf_t *j) {
    int any = 0;
    jb_obj_begin(j);
    { BEGIN("sceKernelGetCpuTemperature", int (*)(int *), f) {
        int t = -1000; int rc = f(&t); jb_kv_int(j, "rc", rc); if (!rc) { jb_kv_int(j, "celsius", t); any++; } END();
    } }
    { BEGIN("sceKernelGetSocSensorTemperature", int (*)(int, int *), f) {
        int t = -1000; int rc = f(0, &t); jb_kv_int(j, "sensor", 0); jb_kv_int(j, "rc", rc);
        if (!rc) { jb_kv_int(j, "celsius", t); any++; } END();
    } }
    { BEGIN("sceKernelGetCpuFrequency", long (*)(void), f) { long hz = f(); jb_kv_int(j, "hz", hz); any++; END(); } }
    { BEGIN("sceKernelGetTscFrequency", uint64_t (*)(void), f) { jb_kv_int(j, "hz", (long long)f()); END(); } }
    { BEGIN("sceKernelGetHwModelName", int (*)(char *), f) {
        char s[1024]; memset(s, 0, sizeof s); int rc = f(s); s[63] = 0; jb_kv_int(j, "rc", rc);
        if (!rc) { jb_kv_str(j, "model", s); any++; } END();
    } }
    jb_obj_end(j);
    return any ? HW_PASS : HW_FAIL;
}

void hw_sce_mem(jbuf_t *j) {
    jb_obj_begin(j);
    size_t dsz = 0;
    { BEGIN("sceKernelGetDirectMemorySize", size_t (*)(void), f) { dsz = f(); jb_kv_int(j, "bytes", (long long)dsz); END(); } }
    { BEGIN("sceKernelAvailableFlexibleMemorySize", int (*)(size_t *), f) {
        size_t a = 0; int rc = f(&a); jb_kv_int(j, "rc", rc); if (!rc) jb_kv_int(j, "bytes", (long long)a); END();
    } }
    if (dsz) {
        { BEGIN("sceKernelAvailableDirectMemorySize", int (*)(off_t, off_t, size_t, off_t *, size_t *), f) {
            off_t ph = 0; size_t a = 0; int rc = f(0, (off_t)dsz, 0, &ph, &a);
            jb_kv_int(j, "rc", rc); if (!rc) jb_kv_int(j, "largest_free_bytes", (long long)a); END();
        } }
    }
    jb_obj_end(j);
}

int hw_step_sce_ext(jbuf_t *j) {
    int any = 0;
    static uint32_t buf[1024];
    jb_obj_begin(j);
    for (int s = 1; s < 8; s++) {
        char k[48]; snprintf(k, sizeof k, "sceKernelGetSocSensorTemperature(%d)", s);
        int (*f)(int, int *) = (int (*)(int, int *))ksym("sceKernelGetSocSensorTemperature");
        if (!f) break;
        jb_key(j, k); jb_obj_begin(j);
        if (hw_call_begin(k)) jb_kv_str(j, "skipped", "crashed before");
        else { int t = -1000; int rc = f(s, &t); hw_call_end(); jb_kv_int(j, "rc", rc); if (!rc) { jb_kv_int(j, "celsius", t); any++; } }
        jb_obj_end(j);
    }
    { BEGIN("sceKernelGetCurrentFanDuty", int (*)(uint16_t *, uint64_t *), f) {
        uint16_t duty[32] = { 0 }; uint64_t ch[32] = { 0 }; int rc = f(duty, ch);
        jb_kv_int(j, "rc", rc); jb_kv_int(j, "duty", duty[0]); jb_kv_int(j, "chassis", (long long)ch[0]); any += !rc; END();
    } }
#define RAW(name, call) { BEGIN(name, int (*)(void *, ...), f) { memset(buf, 0, sizeof buf); int rc = call; \
        jb_kv_int(j, "rc", rc); words(j, buf, 64); any += !rc; END(); } }
    RAW("sceKernelGetSocPowerConsumption", ((int (*)(void *, double))f)(buf, 0.0))
    RAW("sceKernelGetSocClock", f(buf))
    RAW("sceKernelGetCpuCoreClock", f(buf))
    { BEGIN("sceKernelGetCpuUsageAll", int (*)(int *, int *), f) {
        memset(buf, 0, sizeof buf); int cnt = 0; int rc = f((int *)buf, &cnt);
        jb_kv_int(j, "rc", rc); jb_kv_int(j, "count", cnt); words(j, buf, 64); any += !rc; END();
    } }
    RAW("sceKernelIccGetPowerOperatingTime", f(buf))
    RAW("sceKernelIccGetPowerNumberOfBootShutdown", f(buf))
#undef RAW
    jb_obj_end(j);
    return any ? HW_PASS : HW_FAIL;
}
#else /* host fixtures */
int hw_step_sce_basic(jbuf_t *j) {
    jb_puts(j, "{\"fixture\":true,\"sceKernelGetCpuTemperature\":{\"rc\":0,\"celsius\":52},"
               "\"sceKernelGetSocSensorTemperature\":{\"sensor\":0,\"rc\":0,\"celsius\":58},"
               "\"sceKernelGetCpuFrequency\":{\"hz\":3500000000},\"sceKernelGetHwModelName\":{\"rc\":0,\"model\":\"CFI-HOST\"}}");
    return HW_PASS;
}
void hw_sce_mem(jbuf_t *j) {
    jb_puts(j, "{\"fixture\":true,\"sceKernelGetDirectMemorySize\":{\"bytes\":13958643712},"
               "\"sceKernelAvailableFlexibleMemorySize\":{\"rc\":0,\"bytes\":268435456}}");
}
int hw_step_sce_ext(jbuf_t *j) {
    static const uint32_t w[] = { 1, 2, 3, 0, 0 };
    jb_puts(j, "{\"fixture\":true,\"sceKernelGetCurrentFanDuty\":{\"rc\":0,\"duty\":40,\"chassis\":0},\"sceKernelGetSocClock\":{\"rc\":0,");
    j->need_comma = 0; words(j, w, 5); jb_puts(j, "}}");
    return HW_PASS;
}
#endif
