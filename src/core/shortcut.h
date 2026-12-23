/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Home-screen shortcut (docs/archive/PLAN.md §4.5): <app_root>/DASH10000/sce_sys/{param.json,icon0.png} with
   deeplinkUri = http://<interface ip>:<port>/, registered in process (src/ps5/shortcut.c, libSceAppInstUtil
   resolved at run time). Created at every start, in its own thread with a timeout so a hang never touches HTTP.
   Idempotent: param.json identical and the marker (written only after a successful registration) matches ->
   nothing is done. A changed port or interface address rewrites param.json and registers again. */
#ifndef PS5DASH_SHORTCUT_H
#define PS5DASH_SHORTCUT_H
#include "json.h"
#include <stddef.h>
#define SHORTCUT_TITLEID   "DASH10000"
#define SHORTCUT_NAME      "PS5 Dash"
#define SHORTCUT_TIMEOUT_MS 45000   /* AppInstallAll (12.60) re-registers every folder; Transmission allows 40 s */
enum { SC_IDLE = 0, SC_RUNNING, SC_INSTALLED, SC_UNCHANGED, SC_REMOVED, SC_FAILED, SC_TIMEOUT };
const char *shortcut_state_name(int st);
/* param.json text; returns its length or -1 */
int shortcut_param_json(char *out, size_t cap, const char *ip, int port);
/* blocking work (used by the async wrapper and by host tests): root = app root (plat_app_root()).
   Returns SC_UNCHANGED, SC_INSTALLED or SC_FAILED (err filled). force=1 registers even if unchanged. */
int shortcut_sync(const char *root, const char *ip, int port, int force, char *err, size_t cap);
int shortcut_remove(const char *root, char *err, size_t cap);
int shortcut_present(const char *root);
/* async: one worker at a time; a request while running is queued (latest wins). action: "sync" | "force" | "remove" */
void shortcut_request(const char *action, const char *ip, int port);
/* {state, titleId, port, ip, deeplink, present, error, at} */
void shortcut_status_json(jbuf_t *j);
#endif
