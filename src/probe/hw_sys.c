/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Portable collectors (sysctl, statvfs/getfsstat, getifaddrs): H2 sysctl dump, H3 CPU, H4 memory, H5 disks,
   H6 network, H7 sensor-like sysctl names. Values of sensitive names are masked, MAC/IPv4 text is masked. */
#include "hw.h"
#include "hw_live.h"
#include "../core/log.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/param.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <sys/sysctl.h>
#include <net/if.h>
#include <ifaddrs.h>
#include <time.h>
#include <unistd.h>
#ifdef __PROSPERO__
#include "../ps5/ps5util.h"
#include <sys/user.h>
#endif

static long mono_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- walk helpers ---- */
static int skip_rule(const char *name) {
    if (hw_sysctl_skip_builtin(name)) return 1;
    char k[192]; snprintf(k, sizeof k, "sysctl:%s", name);
    return hw_skipped(k);
}
/* crash marker (fsync) before every value read: a crash names the OID, the next start skips it */
static void inflight(const char *name) {
    if (!name) { hw_call_end(); return; }
    char k[192]; snprintf(k, sizeof k, "sysctl:%s", name);
    hw_call_begin(k);
}

static void fmt_value(const hw_oid_t *o, char *v, size_t cap) {
    if (o->err == -1) snprintf(v, cap, "<not read: %s>", (o->kind & 0xf) == 1 ? "node" : "skip rule");
    else if (o->err) snprintf(v, cap, "<errno %d>", o->err);
    else if (hw_name_sensitive(o->name)) snprintf(v, cap, "<masked>");
    else { hw_sysctl_format(o->kind, o->fmt, o->val, o->len, v, cap); hw_mask_text(v); }
}

/* ---- H2: full dump to <dir>/sysctl.txt ---- */
typedef struct { FILE *f; int lines; } dump_t;
static int dump_cb(void *u, const hw_oid_t *o) {
    dump_t *d = u;
    char v[1200];
    fmt_value(o, v, sizeof v);
    fprintf(d->f, "%s\t%s\t%s%s\n", o->name, hw_sysctl_type_name(o->kind), v,
            o->full > o->len && !o->err ? " (truncated)" : "");
    if (++d->lines % 200 == 0) fflush(d->f);
    return 0;
}
int hw_step_sysctl_dump(jbuf_t *j) {
    char p[256]; snprintf(p, sizeof p, "%s/sysctl.txt", hw_dir());
    dump_t d = { fopen(p, "w"), 0 };
    if (!d.f) { jb_printf(j, "{\"error\":\"open %s errno %d\"}", "sysctl.txt", errno); return HW_FAIL; }
    fprintf(d.f, "# ps5-dash probe sysctl dump: name<TAB>type<TAB>value; sensitive names masked\n");
    hw_walk_stats_t st;
    long t0 = mono_ms();
    hw_sysctl_walk(&hw_sysctl_real, skip_rule, inflight, 30000, t0 + 80000, dump_cb, &d, &st);
    fclose(d.f);
    jb_obj_begin(j);
    jb_kv_str(j, "file", "/probe/hw/sysctl.txt");
    jb_kv_int(j, "oids", st.visited); jb_kv_int(j, "read", st.read); jb_kv_int(j, "skipped", st.skipped);
    jb_kv_int(j, "errors", st.errors); jb_kv_int(j, "truncated", st.truncated); jb_kv_int(j, "stopped", st.stopped);
    jb_kv_int(j, "ms", mono_ms() - t0);
    jb_obj_end(j);
    return st.read > 0 ? HW_PASS : HW_FAIL;
}

/* ---- H7: sensor-like names into JSON ---- */
typedef struct { jbuf_t *j; int n; } sens_t;
static int sens_match(const char *n) {
    static const char *w[] = { "temp", "therm", "fan", "volt", "power", "freq", "clock", "usb", "bluetooth",
        "battery", "acpi", "sensor", "model", "machine", "cpu", "icc", "sce", "hdmi", "gpu", "smu", NULL };
    for (int i = 0; w[i]; i++) if (strstr(n, w[i])) return 1;
    return 0;
}
static int sens_cb(void *u, const hw_oid_t *o) {
    sens_t *s = u;
    if (!sens_match(o->name) || (o->kind & 0xf) == 1) return 0;
    char v[600]; fmt_value(o, v, sizeof v);
    jb_kv_str(s->j, o->name, v);
    return ++s->n >= 400;
}
int hw_step_sysctl_sensors(jbuf_t *j) {
    sens_t s = { j, 0 };
    hw_walk_stats_t st;
    jb_obj_begin(j);
    jb_key(j, "values"); jb_obj_begin(j);
    hw_sysctl_walk(&hw_sysctl_real, skip_rule, inflight, 30000, mono_ms() + 50000, sens_cb, &s, &st);
    jb_obj_end(j);
    jb_kv_int(j, "matched", s.n); jb_kv_int(j, "oids", st.visited);
    jb_obj_end(j);
    return s.n ? HW_PASS : HW_FAIL;
}

/* ---- H3: CPU load per core (kern.cp_times, two samples 1 s apart), loadavg, uptime, top processes ---- */
#define HW_MAXCPU 64
#define CPUST 5     /* user nice sys intr idle */
static int cp_times(long *v, int *ncpu) {
    size_t l = sizeof(long) * HW_MAXCPU * CPUST;
    if (hw_sysctlbyname("kern.cp_times", v, &l)) return -1;
    *ncpu = (int)(l / (sizeof(long) * CPUST));
    return *ncpu > 0 ? 0 : -1;
}
#ifdef __FreeBSD__
typedef struct { int pid; char comm[20]; uint64_t rt; long rss_kb, vsz_kb; int pct; } pr_t;
static int procs(pr_t *v, int max) {
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    size_t len = 0;
    if (sysctl(mib, 4, NULL, &len, NULL, 0) || !len) return -1;
    len += len / 4;
    char *b = malloc(len);
    if (!b || sysctl(mib, 4, b, &len, NULL, 0)) { free(b); return -1; }
    int n = 0;
    const size_t need = offsetof(struct kinfo_proc, ki_comm) + sizeof(((struct kinfo_proc *)0)->ki_comm);
    long long psz = 4096; hw_sysctl_num("hw.pagesize", &psz);
    long pg = (long)psz / 1024;
    for (char *p = b; n < max && p + need <= b + len;) {
        struct kinfo_proc *ki = (struct kinfo_proc *)p;
        if (ki->ki_structsize <= 0 || (size_t)ki->ki_structsize < need) break;
        p += ki->ki_structsize;
        v[n].pid = ki->ki_pid; snprintf(v[n].comm, sizeof v[n].comm, "%s", ki->ki_comm);
        v[n].rt = ki->ki_runtime; v[n].rss_kb = (long)ki->ki_rssize * pg; v[n].vsz_kb = (long)(ki->ki_size / 1024);
        v[n].pct = (int)((uint64_t)ki->ki_pctcpu * 1000 / FSCALE);   /* per mille */
        n++;
    }
    free(b);
    return n;
}
#endif
int hw_step_cpu(jbuf_t *j) {
    static long a[HW_MAXCPU * CPUST], b[HW_MAXCPU * CPUST];
    int na = 0, nb = 0, ok = 0;
    long long v;
    jb_obj_begin(j);
    if (!hw_sysctl_num("hw.ncpu", &v)) jb_kv_int(j, "ncpu", v);
    if (!hw_sysctl_num("kern.smp.cpus", &v)) jb_kv_int(j, "smp_cpus", v);
    if (!hw_sysctl_num("hw.clockrate", &v)) jb_kv_int(j, "clockrate_mhz", v);
    char s[128]; size_t sl = sizeof s - 1;
    if (!hw_sysctlbyname("hw.model", s, &sl)) { s[sl] = 0; jb_kv_str(j, "model", s); }
    struct { uint32_t l[3]; long scale; } la; size_t ll = sizeof la;
    if (!hw_sysctlbyname("vm.loadavg", &la, &ll) && la.scale > 0)
        jb_printf(j, ",\"loadavg\":[%.2f,%.2f,%.2f]", (double)la.l[0] / la.scale, (double)la.l[1] / la.scale, (double)la.l[2] / la.scale);
    struct { long s, us; } bt; size_t bl = sizeof bt;
    if (!hw_sysctlbyname("kern.boottime", &bt, &bl) && bt.s > 0) jb_kv_int(j, "uptime_s", (long long)(time(NULL) - bt.s));
#ifdef __FreeBSD__
    static pr_t pa[1024], pb[1024];
    int npa = procs(pa, 1024);
    struct timespec w0, w1; clock_gettime(CLOCK_MONOTONIC, &w0);
#endif
    int have = !cp_times(a, &na);
    usleep(1000000);
    if (have && !cp_times(b, &nb) && nb == na) {
        jb_key(j, "cores_pct"); jb_arr_begin(j);
        for (int c = 0; c < na; c++) {
            long tot = 0, idle = b[c * CPUST + 4] - a[c * CPUST + 4];
            for (int k = 0; k < CPUST; k++) tot += b[c * CPUST + k] - a[c * CPUST + k];
            jb_val_comma(j); jb_printf(j, "%ld", tot > 0 ? (100 * (tot - idle) + tot / 2) / tot : 0);
        }
        jb_arr_end(j); ok = 1;
    } else jb_kv_str(j, "cores_pct", "kern.cp_times not available");
#ifdef __FreeBSD__
    int npb = procs(pb, 1024);
    clock_gettime(CLOCK_MONOTONIC, &w1);
    double wall = (double)(w1.tv_sec - w0.tv_sec) + (double)(w1.tv_nsec - w0.tv_nsec) / 1e9;
    long long ncpu = 16; hw_sysctl_num("hw.ncpu", &ncpu);
    if (npa > 0 && npb > 0) {
        /* cpu% over the 1 s window from ki_runtime deltas; top 20 */
        static int ord[1024]; static long d[1024];
        for (int i = 0; i < npb; i++) {
            d[i] = 0; ord[i] = i;
            for (int k = 0; k < npa; k++) if (pa[k].pid == pb[i].pid) { d[i] = (long)(pb[i].rt - pa[k].rt); break; }
        }
        for (int i = 0; i < npb; i++) for (int k = i + 1; k < npb; k++)
            if (d[ord[k]] > d[ord[i]] || (d[ord[k]] == d[ord[i]] && pb[ord[k]].rss_kb > pb[ord[i]].rss_kb)) { int t = ord[i]; ord[i] = ord[k]; ord[k] = t; }
        jb_kv_int(j, "nprocs", npb);
        jb_key(j, "top"); jb_arr_begin(j);
        for (int i = 0; i < npb && i < 20; i++) {
            pr_t *p = &pb[ord[i]];
            jb_val_comma(j);
            jb_printf(j, "{\"pid\":%d,\"name\":", p->pid); jb_str(j, p->comm);
            jb_printf(j, ",\"idle\":%s,\"cpu_total_pct\":%.1f", hw_proc_is_idle(p->comm) ? "true" : "false",
                      hw_cpu_share(d[ord[i]] / 1e6, wall, (int)ncpu));   /* share of the whole CPU, as the UI shows it */
            jb_printf(j, ",\"cpu_pct\":%.1f,\"pctcpu\":%.1f,\"rss_kb\":%ld,\"vsz_kb\":%ld,\"runtime_s\":%llu}",
                      d[ord[i]] / 10000.0, p->pct / 10.0, p->rss_kb, p->vsz_kb, (unsigned long long)(p->rt / 1000000));
        }
        jb_arr_end(j);
        ok = 1;
    } else jb_kv_str(j, "top", "kern.proc not available");
#else
    jb_kv_str(j, "top", "host build: kinfo_proc differs, not collected");
#endif
    jb_obj_end(j);
    return ok ? HW_PASS : HW_FAIL;
}

/* ---- H4: memory (sysctl) + direct/flexible (sce, hw_sce.c) ---- */
int hw_step_mem(jbuf_t *j) {
    static const char *names[] = { "hw.physmem", "hw.realmem", "hw.usermem", "hw.pagesize", "vm.kmem_size",
        "vm.kmem_size_max", "vm.stats.vm.v_page_count", "vm.stats.vm.v_free_count", "vm.stats.vm.v_wire_count",
        "vm.stats.vm.v_active_count", "vm.stats.vm.v_inactive_count", "vm.stats.vm.v_laundry_count",
        "vm.stats.vm.v_cache_count", "vm.stats.vm.v_page_size", "vm.swap_total", "vm.swap_reserved",
        "vm.stats.vm.v_swappgsin", "vm.stats.vm.v_swappgsout", "hw.memsize", NULL };
    long long v, pg = 4096;
    int got = 0;
    jb_obj_begin(j);
    jb_key(j, "sysctl"); jb_obj_begin(j);
    for (int i = 0; names[i]; i++) if (!hw_sysctl_num(names[i], &v)) { jb_kv_int(j, names[i], v); got++; }
    jb_obj_end(j);
    if (!hw_sysctl_num("vm.stats.vm.v_page_size", &v) || !hw_sysctl_num("hw.pagesize", &v)) pg = v;
    /* summary in MiB */
    jb_key(j, "mib"); jb_obj_begin(j);
    if (!hw_sysctl_num("hw.physmem", &v)) jb_kv_int(j, "physmem", v >> 20);
    static const char *pc[][2] = { { "vm.stats.vm.v_page_count", "total" }, { "vm.stats.vm.v_free_count", "free" },
        { "vm.stats.vm.v_wire_count", "wired" }, { "vm.stats.vm.v_active_count", "active" },
        { "vm.stats.vm.v_inactive_count", "inactive" }, { "vm.stats.vm.v_laundry_count", "laundry" } };
    for (size_t i = 0; i < sizeof pc / sizeof *pc; i++)
        if (!hw_sysctl_num(pc[i][0], &v)) jb_kv_int(j, pc[i][1], (v * pg) >> 20);
    jb_obj_end(j);
    jb_key(j, "sce"); hw_sce_mem(j);
    jb_obj_end(j);
    return got ? HW_PASS : HW_FAIL;
}

/* ---- H5: disks ---- */
static void one_vfs(jbuf_t *j, const char *path) {
    struct statvfs s;
    if (statvfs(path, &s)) return;
    unsigned long long bs = s.f_frsize ? s.f_frsize : s.f_bsize;
    jb_val_comma(j);
    jb_obj_begin(j);
    jb_kv_str(j, "path", path);
    jb_kv_int(j, "total_mb", (long long)((s.f_blocks * bs) >> 20));
    jb_kv_int(j, "free_mb", (long long)((s.f_bavail * bs) >> 20));
    jb_kv_int(j, "files", (long long)s.f_files); jb_kv_int(j, "ffree", (long long)s.f_ffree);
    jb_kv_bool(j, "readonly", (s.f_flag & ST_RDONLY) != 0);
    jb_obj_end(j);
}
typedef int (*getfsstat_fn)(struct statfs *, long, int);
static getfsstat_fn get_getfsstat(void) {
#ifdef __PROSPERO__
    /* getfsstat is not in scripts/allowed-imports.txt: run-time lookup in libkernel */
    static const char *libs[] = { "libkernel_sys.sprx", "libkernel.sprx", "libkernel_web.sprx", NULL };
    for (int i = 0; libs[i]; i++) { void *p = ps5_dsym(libs[i], "getfsstat", 0); if (p) return (getfsstat_fn)p; }
    return NULL;
#else
    return (getfsstat_fn)getfsstat;
#endif
}
int hw_step_disks(jbuf_t *j) {
    static const char *paths[] = { "/", "/data", "/user", "/system", "/system_ex", "/system_data", "/system_tmp",
        "/preinst", "/preinst2", "/update", "/av_contents", "/mnt/sandbox", "/mnt/disc", "/mnt/usb0", "/mnt/usb1",
        "/mnt/usb2", "/mnt/usb3", "/mnt/usb4", "/mnt/usb5", "/mnt/usb6", "/mnt/usb7", "/mnt/ext0", "/mnt/ext1",
        "/hostapp", "/tmp", NULL };
    int ok = 0;
    jb_obj_begin(j);
    jb_key(j, "statvfs"); jb_arr_begin(j);
    for (int i = 0; paths[i]; i++) one_vfs(j, paths[i]);
    jb_arr_end(j);
    getfsstat_fn gf = get_getfsstat();
    jb_key(j, "mounts");
    if (gf && !hw_call_begin("getfsstat")) {
        /* a console with a running app has > 128 mounts, nearly all nullfs of the sandboxes: size first, then filter */
        int cap = gf(NULL, 0, 2 /* MNT_NOWAIT */);
        cap = (cap < 0 ? 0 : cap > 2000 ? 2000 : cap) + 32;
        struct statfs *m = calloc((size_t)cap, sizeof *m);
        int n = m ? gf(m, (long)((size_t)cap * sizeof *m), 2) : -1, hidden = 0;
        hw_call_end();
        if (n < 0) jb_printf(j, "\"getfsstat errno %d\"", errno);
        else {
            jb_arr_begin(j);
            for (int i = 0; i < n && i < cap; i++) {
                if (!hw_mount_useful(m[i].f_mntonname, m[i].f_fstypename)) { hidden++; continue; }
                char from[96]; snprintf(from, sizeof from, "%s", m[i].f_mntfromname); hw_mask_text(from);
                jb_val_comma(j); jb_obj_begin(j);
                jb_kv_str(j, "on", m[i].f_mntonname); jb_kv_str(j, "from", from); jb_kv_str(j, "fs", m[i].f_fstypename);
                jb_kv_int(j, "total_mb", (long long)(((unsigned long long)m[i].f_blocks * m[i].f_bsize) >> 20));
                jb_kv_int(j, "free_mb", (long long)(((unsigned long long)m[i].f_bavail * m[i].f_bsize) >> 20));
                jb_obj_end(j);
            }
            jb_arr_end(j); ok = 1;
            jb_kv_int(j, "mounts_total", n); jb_kv_int(j, "mounts_hidden", hidden);
        }
        free(m);
    } else jb_puts(j, "\"getfsstat not resolved\"");
    /* /dev entries that look like disks */
    jb_key(j, "dev"); jb_arr_begin(j);
    DIR *d = opendir("/dev");
    if (d) {
        struct dirent *e; int n = 0;
        static const char *pre[] = { "nvme", "nvd", "da", "ada", "sd", "usb", "pass", "xpt", "md", "lvd", "sbram", "disk", "ugen", "ssd", "wlan", "bt", NULL };
        while ((e = readdir(d)) && n < 200) {
            for (int i = 0; pre[i]; i++) if (!strncmp(e->d_name, pre[i], strlen(pre[i]))) { jb_val_comma(j); jb_str(j, e->d_name); n++; break; }
        }
        closedir(d); ok = 1;
    }
    jb_arr_end(j);
    char s[512]; size_t sl = sizeof s - 1;
    if (!hw_sysctlbyname("kern.disks", s, &sl)) { s[sl] = 0; jb_kv_str(j, "kern_disks", s); }
    /* geom XML: only name/descr/mediasize/fwheads lines; <ident> (serial) is dropped */
    size_t gl = 0;
    if (!hw_sysctlbyname("kern.geom.confxml", NULL, &gl) && gl && gl < 4 * 1024 * 1024) {
        char *x = malloc(gl + 1);
        if (x && !hw_sysctlbyname("kern.geom.confxml", x, &gl)) {
            x[gl] = 0;
            jb_key(j, "geom"); jb_arr_begin(j);
            int n = 0;
            char *sv = NULL;
            for (char *line = strtok_r(x, "\n", &sv); line && n < 150; line = strtok_r(NULL, "\n", &sv)) {
                while (*line == ' ' || *line == '\t') line++;
                if (!strncmp(line, "<name>", 6) || !strncmp(line, "<descr>", 7) || !strncmp(line, "<mediasize>", 11)
                    || !strncmp(line, "<rotationrate>", 14) || !strncmp(line, "<lunname>", 9)) { jb_val_comma(j); jb_str(j, line); n++; }
            }
            jb_arr_end(j);
        }
        free(x);
    }
    jb_obj_end(j);
    return ok ? HW_PASS : HW_FAIL;
}

/* ---- H6: network interfaces (counters only; MAC and IP addresses are not reported) ---- */
int hw_step_net(jbuf_t *j) {
    struct ifaddrs *ifa = NULL;
    if (getifaddrs(&ifa)) { jb_printf(j, "{\"error\":\"getifaddrs errno %d\"}", errno); return HW_FAIL; }
    int n = 0;
    jb_obj_begin(j);
    jb_key(j, "ifaces"); jb_arr_begin(j);
    for (struct ifaddrs *p = ifa; p; p = p->ifa_next) {
        if (!p->ifa_addr || p->ifa_addr->sa_family != AF_LINK) continue;
        jb_val_comma(j); jb_obj_begin(j);
        jb_kv_str(j, "name", p->ifa_name);
        jb_kv_bool(j, "up", (p->ifa_flags & IFF_UP) != 0);
        jb_kv_bool(j, "running", (p->ifa_flags & IFF_RUNNING) != 0);
        jb_kv_bool(j, "loopback", (p->ifa_flags & IFF_LOOPBACK) != 0);
        int v4 = 0, v6 = 0;
        for (struct ifaddrs *q = ifa; q; q = q->ifa_next)
            if (q->ifa_addr && !strcmp(q->ifa_name, p->ifa_name)) {
                if (q->ifa_addr->sa_family == AF_INET) v4++;
                else if (q->ifa_addr->sa_family == AF_INET6) v6++;
            }
        jb_kv_int(j, "ipv4_addrs", v4); jb_kv_int(j, "ipv6_addrs", v6);
        if (p->ifa_data) {
            const struct if_data *d = p->ifa_data;
            jb_kv_int(j, "mtu", (long long)d->ifi_mtu);
#ifdef __FreeBSD__
            jb_kv_int(j, "link_state", (long long)d->ifi_link_state);
#endif
            jb_kv_int(j, "baudrate", (long long)d->ifi_baudrate);
#ifdef __PROSPERO__
            hw_ifcnt_t c;   /* the SDK's field offsets are wrong for the counters */
            if (!hw_ifdata_decode(d, sizeof *d, &c)) {
                jb_kv_int(j, "rx_bytes", (long long)c.rx_bytes); jb_kv_int(j, "tx_bytes", (long long)c.tx_bytes);
                jb_kv_int(j, "rx_packets", (long long)c.rx_packets); jb_kv_int(j, "tx_packets", (long long)c.tx_packets);
                jb_kv_int(j, "rx_errors", (long long)c.rx_errors); jb_kv_int(j, "tx_errors", (long long)c.tx_errors);
            }
            uint64_t q[sizeof *d / 8]; memcpy(q, d, sizeof q);   /* raw words, to confirm the layout (no addresses in it) */
            jb_key(j, "raw_u64"); jb_arr_begin(j);
            for (size_t i = 0; i < sizeof q / sizeof *q; i++) { jb_val_comma(j); jb_printf(j, "%llu", (unsigned long long)q[i]); }
            jb_arr_end(j);
#else
            jb_kv_int(j, "rx_bytes", (long long)d->ifi_ibytes); jb_kv_int(j, "tx_bytes", (long long)d->ifi_obytes);
            jb_kv_int(j, "rx_packets", (long long)d->ifi_ipackets); jb_kv_int(j, "tx_packets", (long long)d->ifi_opackets);
            jb_kv_int(j, "rx_errors", (long long)d->ifi_ierrors); jb_kv_int(j, "tx_errors", (long long)d->ifi_oerrors);
            jb_kv_int(j, "rx_drops", (long long)d->ifi_iqdrops); jb_kv_int(j, "collisions", (long long)d->ifi_collisions);
#endif
        }
        jb_obj_end(j);
        n++;
    }
    jb_arr_end(j);
    jb_kv_str(j, "note", "MAC/IP addresses are not collected; Wi-Fi RSSI has no read-only API here");
    jb_obj_end(j);
    freeifaddrs(ifa);
    return n ? HW_PASS : HW_FAIL;
}
