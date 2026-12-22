/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PS5 platform layer (payload SDK). Process list after Transmission-PS5 src/manager/procinfo.c (GPL-3.0),
   home-screen tile after leonida-enhanced-edition src/webui_shortcut.h, notifications after
   ps5-payload-manager src/notification.c (GPL-3.0). Every system library call that is not in libkernel/libc is
   resolved at run time with kernel_dynlib_* so the ELF has no extra NEEDED entries. */
#include "../core/platform.h"
#include "../core/log.h"
#include "../core/netif.h"
#include <errno.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/param.h>
#include <sys/socket.h>
#include <sys/socketvar.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <netinet/in_pcb.h>
#include <netinet/tcp_var.h>
#include <netinet/tcp_fsm.h>
#include <unistd.h>
#include <ps5/kernel.h>

typedef struct { char useless1[45]; char message[3075]; } notify_request_t;
int sceKernelSendNotificationRequest(int device, notify_request_t *req, size_t size, int flags);

const char *plat_name(void) { return "ps5"; }
const char *plat_data_dir(void) { return "/data/ps5-dash"; }

void plat_notify(const char *msg) {
    notify_request_t req;
    memset(&req, 0, sizeof req);
    snprintf(req.message, sizeof req.message, "%s", msg);
    sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
    lg("notify: %s", msg);
}

static void *dsym(const char *lib, const char *name, int by_nid) {
    uint32_t h = 0;
    if (kernel_dynlib_handle(-1, lib, &h)) return NULL;
    intptr_t p = by_nid ? kernel_dynlib_resolve(-1, h, name) : kernel_dynlib_dlsym(-1, h, name);
    return p == 0 || p == -1 ? NULL : (void *)p;
}


/* sysctlbyname is not in scripts/allowed-imports.txt: resolve the name with the classic {0,3} name2oid query */
static int my_sysctlbyname(const char *name, void *old, size_t *oldlen, void *nw, size_t nwlen) {
    int qmib[2] = { 0, 3 }, mib[CTL_MAXNAME];
    size_t ml = sizeof mib;
    if (sysctl(qmib, 2, mib, &ml, (void *)name, strlen(name))) return -1;
    return sysctl(mib, (u_int)(ml / sizeof(int)), old, oldlen, nw, nwlen);
}

void plat_sysinfo(jbuf_t *j) {
    jb_obj_begin(j);
    jb_kv_int(j, "pid", getpid());
    /* kern.sdk_version (fw in hex, e.g. 0x12600000) -- best effort */
    uint32_t sdk = 0; size_t sl = sizeof sdk;
    if (!my_sysctlbyname("kern.sdk_version", &sdk, &sl, NULL, 0)) {
        jb_key(j, "sdk_version_hex"); jb_printf(j, "\"0x%08x\"", sdk); j->need_comma = 1;
    }
    jb_obj_end(j);
}

/* ---- S1: process list ---- */
static char *sysctl_alloc(int *mib, u_int n, size_t *outlen) {
    size_t len = 0;
    if (sysctl(mib, n, NULL, &len, NULL, 0) || !len) return NULL;
    for (int tries = 0; tries < 3; tries++) {
        len += len / 4 + 4096;
        char *b = malloc(len);
        if (!b) return NULL;
        if (!sysctl(mib, n, b, &len, NULL, 0)) { *outlen = len; return b; }
        free(b);
        if (errno != ENOMEM) return NULL;
    }
    return NULL;
}

typedef struct { int pid; char comm[MAXCOMLEN + 1]; int stat; } proc_t;

static int proc_list(proc_t **out) {
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    size_t len = 0;
    char *b = sysctl_alloc(mib, 4, &len);
    if (!b) return -1;
    const size_t need = offsetof(struct kinfo_proc, ki_comm) + sizeof(((struct kinfo_proc *)0)->ki_comm);
    int n = 0, cap = 64;
    proc_t *v = malloc(sizeof *v * (size_t)cap);
    for (char *p = b; v && p + need <= b + len;) {
        struct kinfo_proc *ki = (struct kinfo_proc *)p;
        if (ki->ki_structsize <= 0 || (size_t)ki->ki_structsize < need) break;
        p += ki->ki_structsize;
        if (n == cap) { cap *= 2; proc_t *nv = realloc(v, sizeof *v * (size_t)cap); if (!nv) break; v = nv; }
        v[n].pid = ki->ki_pid; v[n].stat = ki->ki_stat;
        snprintf(v[n].comm, sizeof v[n].comm, "%s", ki->ki_comm);
        n++;
    }
    free(b);
    *out = v;
    return v ? n : -1;
}

#ifdef PS5DASH_PROBE   /* S1/S2 spikes: probe ELF only */
int plat_spike_proclist(jbuf_t *j) {
    proc_t *v = NULL;
    int n = proc_list(&v);
    jb_obj_begin(j);
    jb_kv_int(j, "count", n);
    jb_key(j, "procs"); jb_arr_begin(j);
    for (int i = 0; i < n; i++) {
        jb_val_comma(j); jb_obj_begin(j);
        jb_kv_int(j, "pid", v[i].pid); jb_kv_str(j, "name", v[i].comm); jb_kv_int(j, "stat", v[i].stat);
        jb_obj_end(j);
    }
    jb_arr_end(j);
    jb_obj_end(j);
    free(v);
    return n > 0 ? SPIKE_PASS : SPIKE_FAIL;
}

/* ---- S2a: listening sockets per process via KERN_PROC_FILEDESC ---- */
static int sa_port(const struct sockaddr_storage *ss, int *family) {
    *family = ss->ss_family;
    if (ss->ss_family == AF_INET) return ntohs(((const struct sockaddr_in *)ss)->sin_port);
    if (ss->ss_family == AF_INET6) return ntohs(((const struct sockaddr_in6 *)ss)->sin6_port);
    return -1;
}

int plat_spike_filedesc_sockets(jbuf_t *j) {
    proc_t *v = NULL;
    int n = proc_list(&v);
    int procs_ok = 0, procs_err = 0, entries = 0, sockets = 0, inet = 0;
    jb_obj_begin(j);
    jb_kv_int(j, "kinfo_file_size", (long long)sizeof(struct kinfo_file));
    jb_key(j, "sockets"); jb_arr_begin(j);
    for (int i = 0; i < n; i++) {
        if (v[i].pid <= 1 || v[i].stat == 5 /* zombie */) continue;
        int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_FILEDESC, v[i].pid };
        size_t len = 0;
        char *b = sysctl_alloc(mib, 4, &len);
        if (!b) { procs_err++; continue; }
        procs_ok++;
        for (char *p = b; p + offsetof(struct kinfo_file, kf_path) <= b + len;) {
            struct kinfo_file *kf = (struct kinfo_file *)p;
            if (kf->kf_structsize <= 0 || p + kf->kf_structsize > b + len) break;
            p += kf->kf_structsize;
            entries++;
            if (kf->kf_type != KF_TYPE_SOCKET) continue;
            sockets++;
            int fam = 0;
            int port = sa_port(&kf->kf_sa_local, &fam);
            if (port < 0) continue;
            inet++;
            jb_val_comma(j); jb_obj_begin(j);
            jb_kv_int(j, "pid", v[i].pid); jb_kv_str(j, "name", v[i].comm);
            jb_kv_int(j, "fd", kf->kf_fd); jb_kv_int(j, "family", fam);
            jb_kv_int(j, "type", kf->kf_sock_type); jb_kv_int(j, "proto", kf->kf_sock_protocol);
            jb_kv_int(j, "local_port", port);
            jb_obj_end(j);
        }
        free(b);
    }
    jb_arr_end(j);
    jb_kv_int(j, "procs", n); jb_kv_int(j, "procs_ok", procs_ok); jb_kv_int(j, "procs_err", procs_err);
    jb_kv_int(j, "entries", entries); jb_kv_int(j, "socket_entries", sockets); jb_kv_int(j, "inet_sockets", inet);
    jb_obj_end(j);
    free(v);
    return inet > 0 ? SPIKE_PASS : SPIKE_FAIL;
}

/* ---- S2b: TCP PCB list (FreeBSD 11 xtcpcb layout from the SDK headers; record length taken from xt_len) ---- */
int plat_spike_pcblist(jbuf_t *j) {
    size_t len = 0;
    jb_obj_begin(j);
    jb_kv_int(j, "sizeof_xtcpcb", (long long)sizeof(struct xtcpcb));
    if (my_sysctlbyname("net.inet.tcp.pcblist", NULL, &len, NULL, 0) || !len) {
        jb_kv_int(j, "errno", errno); jb_obj_end(j); return SPIKE_FAIL;
    }
    len += len / 4 + 4096;
    char *b = malloc(len);
    if (!b || my_sysctlbyname("net.inet.tcp.pcblist", b, &len, NULL, 0)) {
        jb_kv_int(j, "errno", errno); jb_obj_end(j); free(b); return SPIKE_FAIL;
    }
    jb_kv_int(j, "bytes", (long long)len);
    struct xinpgen *g = (struct xinpgen *)b;
    int listen = 0, records = 0, bad_len = 0;
    jb_kv_int(j, "xig_len", (long long)g->xig_len); jb_kv_int(j, "xig_count", g->xig_count);
    jb_key(j, "listen"); jb_arr_begin(j);
    if (g->xig_len >= sizeof *g && g->xig_len < len) {
        for (char *p = b + g->xig_len; p + sizeof(size_t) <= b + len;) {
            struct xtcpcb *x = (struct xtcpcb *)p;
            if (x->xt_len <= sizeof(struct xinpgen)) break;              /* trailing xinpgen */
            if (x->xt_len != sizeof *x) bad_len++;
            if (p + x->xt_len > b + len || x->xt_len < offsetof(struct xtcpcb, xt_socket)) break;
            records++;
            if (x->xt_tp.t_state == TCPS_LISTEN) {
                listen++;
                jb_val_comma(j); jb_printf(j, "%u", (unsigned)ntohs(x->xt_inp.inp_lport)); j->need_comma = 1;
            }
            p += x->xt_len;
        }
    }
    jb_arr_end(j);
    jb_kv_int(j, "records", records); jb_kv_int(j, "len_mismatch", bad_len);
    jb_obj_end(j);
    free(b);
    return listen > 0 && !bad_len ? SPIKE_PASS : SPIKE_FAIL;
}
#endif /* PS5DASH_PROBE */

/* ---- run-time library loading (no NEEDED entries) ---- */
typedef int (*load_start_fn)(const char *, size_t, const void *, uint32_t, void *, int *);

static load_start_fn loader(void) {
    static const char *const kern[] = { "libkernel_sys.sprx", "libkernel.sprx", "libkernel_web.sprx" };
    for (size_t i = 0; i < sizeof kern / sizeof *kern; i++) {
        void *f = dsym(kern[i], "sceKernelLoadStartModule", 0);
        if (f) return (load_start_fn)f;
    }
    return NULL;
}

/* makes sure lib is loaded in this process; adds {"lib":..,"state":"present|loaded|failed","rc":..} to j */
static int ensure_lib(const char *lib, jbuf_t *j) {
    uint32_t h = 0;
    jb_val_comma(j); jb_obj_begin(j); jb_kv_str(j, "lib", lib);
    if (!kernel_dynlib_handle(-1, lib, &h)) { jb_kv_str(j, "state", "present"); jb_obj_end(j); return 0; }
    load_start_fn ld = loader();
    char path[128];
    snprintf(path, sizeof path, "/system/common/lib/%s", lib);
    int res = 0, id = ld ? ld(path, 0, NULL, 0, NULL, &res) : -1;
    int ok = !kernel_dynlib_handle(-1, lib, &h);
    jb_kv_str(j, "state", ok ? "loaded" : ld ? "failed" : "no_loader");
    jb_kv_int(j, "rc", id);
    jb_obj_end(j);
    lg("lib %s: %s (rc 0x%08x)", lib, ok ? "loaded" : "FAILED", (unsigned)id);
    return ok ? 0 : -1;
}

#ifdef PS5DASH_PROBE   /* S6 spike: probe ELF only (the app uses src/ps5/shortcut.c) */

/* ---- S6: home-screen tile, in process ---- */
#define TILE_ID  "DASH10000"
#define TILE_DIR "/user/app/" TILE_ID
#define TILE_SYS TILE_DIR "/sce_sys"
extern const unsigned char g_icon0_png[];
extern const unsigned int g_icon0_png_len;

static int write_file(const char *path, const void *d, size_t n) {
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    int ok = fwrite(d, 1, n, f) == n;
    return !fclose(f) && ok ? 0 : -1;
}

static int tile_present(void) { struct stat st; return !stat(TILE_SYS "/param.json", &st); }

typedef struct { uint32_t sz, user_id, app_opt; uint64_t crash_report; uint32_t check_flag; } lnc_param_t;

int plat_spike_shortcut(const char *action, int port, jbuf_t *j) {
    int rc = 0, res = SPIKE_FAIL;
    jb_obj_begin(j);
    jb_kv_str(j, "action", action);
    jb_kv_str(j, "title_id", TILE_ID);
    if (!strcmp(action, "status")) {
        jb_kv_bool(j, "present", tile_present());
        jb_obj_end(j);
        return SPIKE_PASS;
    }
    jb_key(j, "libs"); jb_arr_begin(j);
    int libs_ok = 1;
    if (!strcmp(action, "open")) {
        libs_ok = !ensure_lib("libSceUserService.sprx", j) && !ensure_lib("libSceSystemService.sprx", j);
    } else {
        /* order matters: libSceIpmi before libSceAppInstUtil, otherwise the system may hang (Transmission-PS5) */
        libs_ok = !ensure_lib("libSceIpmi.sprx", j) && !ensure_lib("libSceAppInstUtil.sprx", j);
    }
    jb_arr_end(j);
    if (!libs_ok) { jb_kv_str(j, "error", "library"); goto done; }

    if (!strcmp(action, "open")) {
        int (*uinit)(void *) = dsym("libSceUserService.sprx", "sceUserServiceInitialize", 0);
        int (*fg)(int *) = dsym("libSceUserService.sprx", "sceUserServiceGetForegroundUser", 0);
        int (*linit)(void) = dsym("libSceSystemService.sprx", "sceLncUtilInitialize", 0);
        int (*launch)(const char *, const char *[], lnc_param_t *) = dsym("libSceSystemService.sprx", "sceLncUtilLaunchApp", 0);
        if (!fg || !launch) { jb_kv_str(j, "error", "resolve"); goto done; }
        if (uinit) uinit(NULL);
        if (linit) linit();
        int user = 0;
        rc = fg(&user);
        jb_kv_int(j, "user", user);
        if (rc) { jb_kv_str(j, "error", "foreground_user"); goto done; }
        lnc_param_t p; memset(&p, 0, sizeof p);
        p.sz = sizeof p; p.user_id = (uint32_t)user;
        rc = launch(TILE_ID, NULL, &p);
        lg("shortcut: launch %s -> 0x%08x", TILE_ID, (unsigned)rc);
        res = ((uint32_t)rc & 0x80000000u) ? SPIKE_FAIL : SPIKE_PASS;
        goto done;
    }

    int (*init)(void) = dsym("libSceAppInstUtil.sprx", "sceAppInstUtilInitialize", 0);
    if (!init) { jb_kv_str(j, "error", "resolve_init"); goto done; }
    rc = init();
    jb_kv_int(j, "init_rc", rc);
    if (rc) { jb_kv_str(j, "error", "init"); goto done; }

    if (!strcmp(action, "create")) {
        char pj[512], ip[48];
        if (!netif_ip(ip, sizeof ip)) snprintf(ip, sizeof ip, "127.0.0.1");
        jb_kv_str(j, "deeplink_ip", ip);
        int n = snprintf(pj, sizeof pj,
            "{\n  \"titleId\": \"" TILE_ID "\",\n  \"applicationCategoryType\": 65536,\n"
            "  \"deeplinkUri\": \"http://%s:%d/\",\n"
            "  \"localizedParameters\": {\n    \"defaultLanguage\": \"en-US\",\n"
            "    \"en-US\": { \"titleName\": \"PS5 Dash\" }\n  }\n}\n", ip, port);
        mkdir("/user/app", 0755); mkdir(TILE_DIR, 0755); mkdir(TILE_SYS, 0755);
        if (write_file(TILE_SYS "/param.json", pj, (size_t)n) ||
            write_file(TILE_SYS "/icon0.png", g_icon0_png, g_icon0_png_len)) {
            jb_kv_str(j, "error", "write"); jb_kv_int(j, "errno", errno); goto done;
        }
        /* Wudg3Xe3heE = sceAppInstUtilAppInstallTitleDir; not exported on 12.60 -> AppInstallAll (Payload Manager, Leonida) */
        int (*dir)(const char *, const char *, void *) = dsym("libSceAppInstUtil.sprx", "Wudg3Xe3heE", 1);
        jb_kv_bool(j, "title_dir_resolved", dir != NULL);
        if (dir) rc = dir(TILE_ID, "/user/app/", NULL);
        else {
            int (*all)(void *) = dsym("libSceAppInstUtil.sprx", "sceAppInstUtilAppInstallAll", 0);
            jb_kv_bool(j, "install_all_resolved", all != NULL);
            if (!all) { jb_kv_str(j, "error", "resolve_install"); goto done; }
            rc = all(NULL);
            jb_kv_str(j, "method", "install_all");
        }
        lg("shortcut: install %s (port %d) -> 0x%08x", TILE_ID, port, (unsigned)rc);
        jb_kv_int(j, "install_rc", rc);
        jb_kv_int(j, "port", port);
        res = rc == 0 ? SPIKE_PASS : SPIKE_FAIL;
    } else if (!strcmp(action, "remove")) {
        int (*un)(const char *) = dsym("libSceAppInstUtil.sprx", "sceAppInstUtilAppUnInstall", 0);
        if (!un) { jb_kv_str(j, "error", "resolve_uninstall"); goto done; }
        rc = un(TILE_ID);
        lg("shortcut: uninstall %s -> 0x%08x", TILE_ID, (unsigned)rc);
        unlink(TILE_SYS "/param.json"); unlink(TILE_SYS "/icon0.png");
        /* no rmdir: not in the verified import list; AppUnInstall removes the folder itself */
        jb_kv_int(j, "uninstall_rc", rc);
        res = tile_present() ? SPIKE_FAIL : SPIKE_PASS;
    } else {
        jb_kv_str(j, "error", "unknown_action");
    }
done:
    jb_kv_bool(j, "present", tile_present());
    jb_obj_end(j);
    return res;
}
#endif /* PS5DASH_PROBE */

/* ---- shared helpers (ps5util.h) ---- */
#include "ps5util.h"
void *ps5_dsym(const char *lib, const char *name, int by_nid) { return dsym(lib, name, by_nid); }
int ps5_load_lib(const char *lib) {
    jbuf_t j; jb_init(&j);
    int r = ensure_lib(lib, &j);
    jb_free(&j);
    return r;
}

/* ---- M2: level A (process names); A' (KERN_PROC_FILEDESC ports) rejected, S2 FAIL on 12.60 ---- */
int plat_proclist(char (*names)[PLAT_COMM_MAX], int max) {
    proc_t *v = NULL;
    int n = proc_list(&v), k = 0;
    for (int i = 0; i < n && k < max; i++) {
        if (v[i].stat == 5) continue;                   /* zombie */
        snprintf(names[k++], PLAT_COMM_MAX, "%s", v[i].comm);
    }
    free(v);
    return n < 0 ? -1 : k;
}

/* ---- single instance: other copies of our ELFs by EXACT process name (S1 works on 12.60) ----
   elfldr names every payload "payload.elf" unless it renames itself (Transmission, Leonida, Payload Manager:
   syscall(SYS_thr_set_name, -1, name)); builds before this fix did not, so they cannot be told from foreign payloads
   and are never touched. */
#include <sys/syscall.h>
void plat_set_process_name(const char *name) { syscall(SYS_thr_set_name, -1, name); }

int plat_proc_stats(int *pids, char (*names)[PLAT_COMM_MAX], int *stats, int max) {
    proc_t *v = NULL;
    int n = proc_list(&v), k = 0;
    for (int i = 0; i < n && k < max; i++) {
        if (v[i].stat == 5) continue;
        pids[k] = v[i].pid; stats[k] = v[i].stat; snprintf(names[k], PLAT_COMM_MAX, "%s", v[i].comm); k++;
    }
    free(v);
    return n < 0 ? -1 : k;
}

int plat_proc_pids(int *pids, char (*names)[PLAT_COMM_MAX], int max) {
    int st[256];
    return plat_proc_stats(pids, names, st, max < 256 ? max : 256);
}

int plat_peer_pids(int *pids, int max) {
    static const char *const ours[] = { "ps5-dash.elf", "ps5-dash-probe.elf" };
    proc_t *v = NULL;
    int n = proc_list(&v), k = 0, self = getpid();
    for (int i = 0; i < n && k < max; i++) {
        if (v[i].pid == self || v[i].stat == 5) continue;
        for (size_t q = 0; q < sizeof ours / sizeof *ours; q++)
            if (!strcmp(v[i].comm, ours[q])) { pids[k++] = v[i].pid; break; }
    }
    free(v);
    return n < 0 ? -1 : k;
}

/* From the whole list, not KERN_PROC_PID: on 12.60 the single-pid query with sizeof(struct kinfo_proc) failed for
   processes that the list shows ("peer pid 186 before: gone" right after it was listed, ps5-dash-fix3.log) */
int plat_proc_info(int pid, int *ppid, int *stat, long *flag, int *nthreads, char *name, size_t cap) {
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 }, rc = -1;
    size_t len = 0;
    char *b = sysctl_alloc(mib, 4, &len);
    const size_t need = offsetof(struct kinfo_proc, ki_comm) + sizeof(((struct kinfo_proc *)0)->ki_comm);
    for (char *p = b; b && p + need <= b + len;) {
        struct kinfo_proc *ki = (struct kinfo_proc *)p;
        if (ki->ki_structsize <= 0 || (size_t)ki->ki_structsize < need || p + ki->ki_structsize > b + len) break;
        p += ki->ki_structsize;
        if (ki->ki_pid != pid) continue;
        *ppid = ki->ki_ppid; *stat = ki->ki_stat; *flag = ki->ki_flag;
        *nthreads = (size_t)ki->ki_structsize >= offsetof(struct kinfo_proc, ki_numthreads) + sizeof ki->ki_numthreads ? ki->ki_numthreads : 0;
        snprintf(name, cap, "%s", ki->ki_comm);
        rc = 0;
        break;
    }
    free(b);
    return rc;
}

#include <signal.h>
int plat_kill(int pid, int sig) { return kill(pid, sig); }
