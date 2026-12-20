/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "shortcut.h"
#include "jsonp.h"
#include "log.h"
#include "platform.h"
#include "task.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

extern const unsigned char g_icon0_png[];
extern const unsigned int g_icon0_png_len;

const char *shortcut_state_name(int st) {
    static const char *const n[] = { "idle", "running", "installed", "unchanged", "removed", "failed", "timeout" };
    return st >= 0 && st <= SC_TIMEOUT ? n[st] : "idle";
}

int shortcut_param_json(char *out, size_t cap, const char *ip, int port) {
    int n = snprintf(out, cap,
        "{\n  \"titleId\": \"" SHORTCUT_TITLEID "\",\n  \"applicationCategoryType\": 65536,\n"
        "  \"deeplinkUri\": \"http://%s:%d/\",\n"
        "  \"localizedParameters\": {\n    \"defaultLanguage\": \"en-US\",\n"
        "    \"en-US\": { \"titleName\": \"" SHORTCUT_NAME "\" },\n"
        "    \"ru-RU\": { \"titleName\": \"" SHORTCUT_NAME "\" }\n  }\n}\n", ip, port);
    return n > 0 && (size_t)n < cap ? n : -1;
}

static void paths(const char *root, char *dir, char *sys, char *param, char *icon, char *marker, size_t cap) {
    snprintf(dir, cap, "%s/" SHORTCUT_TITLEID, root);
    snprintf(sys, cap, "%s/sce_sys", dir);
    snprintf(param, cap, "%s/param.json", sys);
    snprintf(icon, cap, "%s/icon0.png", sys);
    snprintf(marker, cap, "%s/.ps5dash-registered", dir);   /* written only after a successful registration */
}

static long read_file(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = 0;
    return (long)n;
}

static int write_file(const char *path, const void *d, size_t n) {
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    int ok = fwrite(d, 1, n, f) == n;
    ok = !fclose(f) && ok;
    if (!ok || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

int shortcut_present(const char *root) {
    char d[256], s[256], p[256], i[256], m[256];
    paths(root, d, s, p, i, m, sizeof d);
    struct stat st;
    return !stat(p, &st) && !stat(m, &st);
}

int shortcut_sync(const char *root, const char *ip, int port, int force, char *err, size_t cap) {
    char d[256], s[256], p[256], i[256], m[256], want[600], have[600], mark[600];
    paths(root, d, s, p, i, m, sizeof d);
    err[0] = 0;
    int n = shortcut_param_json(want, sizeof want, ip, port);
    if (n < 0) { snprintf(err, cap, "param.json too long"); return SC_FAILED; }
    struct stat st;
    int icon_ok = !stat(i, &st) && st.st_size == (off_t)g_icon0_png_len;
    if (!force && icon_ok && read_file(p, have, sizeof have) == n && !strcmp(have, want) &&
        read_file(m, mark, sizeof mark) == n && !strcmp(mark, want)) return SC_UNCHANGED;
    mkdir(root, 0755); mkdir(d, 0755); mkdir(s, 0755);
    unlink(m);
    if (write_file(p, want, (size_t)n) || (!icon_ok && write_file(i, g_icon0_png, g_icon0_png_len))) {
        snprintf(err, cap, "write %s (errno %d)", s, errno);
        return SC_FAILED;
    }
    int rc = 0;
    if (plat_appinst_install(SHORTCUT_TITLEID, &rc, err, cap)) {
        if (!err[0]) snprintf(err, cap, "install 0x%08X", (unsigned)rc);
        return SC_FAILED;
    }
    if (write_file(m, want, (size_t)n)) { snprintf(err, cap, "write marker (errno %d)", errno); return SC_FAILED; }
    lg("shortcut: %s registered, deeplink http://%s:%d/", SHORTCUT_TITLEID, ip, port);
    return SC_INSTALLED;
}

int shortcut_remove(const char *root, char *err, size_t cap) {
    char d[256], s[256], p[256], i[256], m[256];
    paths(root, d, s, p, i, m, sizeof d);
    int rc = 0;
    err[0] = 0;
    int r = plat_appinst_uninstall(SHORTCUT_TITLEID, &rc, err, cap);
    unlink(m); unlink(p); unlink(i);
    if (r) { if (!err[0]) snprintf(err, cap, "uninstall 0x%08X", (unsigned)rc); return SC_FAILED; }
    return SC_REMOVED;
}

/* ---- async ---- */
typedef struct { char action[8], ip[48]; int port; } sc_req_t;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static sc_req_t g_pending, g_cur;
static int g_has_pending, g_worker, g_hung;
static int g_state = SC_IDLE, g_port;
static char g_ip[48], g_err[160];
static time_t g_at;

static int sc_task(jbuf_t *j, void *arg) {
    sc_req_t *rq = arg;
    char err[160];
    int st = !strcmp(rq->action, "remove") ? shortcut_remove(plat_app_root(), err, sizeof err)
                                           : shortcut_sync(plat_app_root(), rq->ip, rq->port, !strcmp(rq->action, "force"), err, sizeof err);
    jb_obj_begin(j); jb_kv_int(j, "state", st); jb_kv_str(j, "error", err); jb_obj_end(j);
    return st == SC_FAILED;
}

static void *worker(void *unused) {
    for (;;) {
        pthread_mutex_lock(&mu);
        if (!g_has_pending) { g_worker = 0; pthread_mutex_unlock(&mu); return NULL; }
        g_cur = g_pending; g_has_pending = 0;   /* g_cur is static: stays valid if the call hangs */
        g_state = SC_RUNNING;
        pthread_mutex_unlock(&mu);
        jbuf_t out; jb_init(&out);
        int rc = 0, tr = task_run_timeout(sc_task, &g_cur, SHORTCUT_TIMEOUT_MS, &out, &rc);
        int st = SC_FAILED; char err[160] = "";
        if (tr == 1) { st = SC_TIMEOUT; snprintf(err, sizeof err, "no answer in %d s", SHORTCUT_TIMEOUT_MS / 1000); }
        else if (tr < 0) snprintf(err, sizeof err, "thread");
        else if (!out.oom && out.buf) {
            jnode_t *o = jp_parse(out.buf, out.len, NULL, 0);
            st = (int)jp_num(o, "state", SC_FAILED);
            snprintf(err, sizeof err, "%s", jp_str(o, "error", ""));
            jp_free(o);
        }
        jb_free(&out);
        if (st == SC_FAILED || st == SC_TIMEOUT) lg("shortcut: %s %s: %s", g_cur.action, shortcut_state_name(st), err);
        pthread_mutex_lock(&mu);
        g_state = st; g_at = time(NULL);
        snprintf(g_err, sizeof g_err, "%s", err);
        if (strcmp(g_cur.action, "remove")) { g_port = g_cur.port; snprintf(g_ip, sizeof g_ip, "%s", g_cur.ip); }
        if (st == SC_TIMEOUT) { g_hung = 1; g_has_pending = 0; g_worker = 0; pthread_mutex_unlock(&mu); return NULL; }
        pthread_mutex_unlock(&mu);
    }
}

void shortcut_request(const char *action, const char *ip, int port) {
    pthread_mutex_lock(&mu);
    if (g_hung) {   /* a hung system call may still finish; never start a second one next to it */
        pthread_mutex_unlock(&mu);
        lg("shortcut: %s skipped, the previous attempt hung", action);
        return;
    }
    snprintf(g_pending.action, sizeof g_pending.action, "%s", action);
    snprintf(g_pending.ip, sizeof g_pending.ip, "%s", ip ? ip : "");
    g_pending.port = port;
    g_has_pending = 1;
    int start = !g_worker;
    if (start) g_worker = 1;
    pthread_mutex_unlock(&mu);
    if (start) {
        pthread_t t; pthread_attr_t a;
        pthread_attr_init(&a);
        pthread_attr_setstacksize(&a, 256 * 1024);
        int prc = pthread_create(&t, &a, worker, NULL);
        if (!prc) pthread_detach(t);   /* pthread_attr_setdetachstate is not in the verified import list */
        if (prc) { pthread_mutex_lock(&mu); g_worker = 0; g_state = SC_FAILED; snprintf(g_err, sizeof g_err, "thread"); pthread_mutex_unlock(&mu); }
        pthread_attr_destroy(&a);
    }
}

void shortcut_status_json(jbuf_t *j) {
    pthread_mutex_lock(&mu);
    int st = g_state, port = g_port, hung = g_hung; time_t at = g_at;
    char ip[48], err[160];
    snprintf(ip, sizeof ip, "%s", g_ip); snprintf(err, sizeof err, "%s", g_err);
    pthread_mutex_unlock(&mu);
    jb_obj_begin(j);
    jb_kv_str(j, "titleId", SHORTCUT_TITLEID);
    jb_kv_str(j, "state", shortcut_state_name(st));
    jb_kv_bool(j, "present", shortcut_present(plat_app_root()));
    if (port > 0) { jb_kv_int(j, "port", port); jb_kv_str(j, "ip", ip); char dl[96]; snprintf(dl, sizeof dl, "http://%s:%d/", ip, port); jb_kv_str(j, "deeplink", dl); }
    else { jb_kv_raw(j, "port", NULL); jb_kv_raw(j, "ip", NULL); jb_kv_raw(j, "deeplink", NULL); }
    jb_kv_str(j, "error", err[0] ? err : NULL);
    jb_kv_bool(j, "hung", hung);
    if (at) jb_kv_int(j, "at", (long long)at); else jb_kv_raw(j, "at", NULL);
    jb_obj_end(j);
}
