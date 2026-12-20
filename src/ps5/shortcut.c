/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Home-screen shortcut registration, in process like leonida-enhanced-edition src/webui_shortcut.h (GPL-3.0):
   libSceAppInstUtil is NOT linked (no NEEDED entry, no import - lesson of the Leonida 1.3.0 bisection); it is loaded
   and resolved at run time. libSceIpmi is loaded first, otherwise the system may hang (Transmission-PS5).
   The caller (src/core/shortcut.c) runs this in its own thread with a timeout. */
#include "../core/log.h"
#include "../core/platform.h"
#include "ps5util.h"
#include <stdio.h>

#define APPINST "libSceAppInstUtil.sprx"

const char *plat_app_root(void) { return "/user/app"; }

static int appinst_init(int *rc, char *err, size_t cap) {
    if (ps5_load_lib("libSceIpmi.sprx") || ps5_load_lib(APPINST)) { snprintf(err, cap, "load " APPINST); return -1; }
    int (*init)(void) = (int (*)(void))ps5_dsym(APPINST, "sceAppInstUtilInitialize", 0);
    if (!init) { snprintf(err, cap, "resolve sceAppInstUtilInitialize"); return -1; }
    *rc = init();
    if (*rc) { snprintf(err, cap, "AppInstUtil init 0x%08X", (unsigned)*rc); return -1; }
    return 0;
}

int plat_appinst_install(const char *titleid, int *rc, char *err, size_t cap) {
    *rc = 0;
    if (appinst_init(rc, err, cap)) return -1;
    /* Wudg3Xe3heE = sceAppInstUtilAppInstallTitleDir (registers only this folder) */
    int (*dir)(const char *, const char *, void *) = (int (*)(const char *, const char *, void *))ps5_dsym(APPINST, "Wudg3Xe3heE", 1);
    if (!dir) dir = (int (*)(const char *, const char *, void *))ps5_dsym(APPINST, "sceAppInstUtilAppInstallTitleDir", 0);
    if (!dir) { snprintf(err, cap, "resolve AppInstallTitleDir"); return -1; }
    *rc = dir(titleid, "/user/app/", NULL);
    lg("shortcut: AppInstallTitleDir %s -> 0x%08X", titleid, (unsigned)*rc);
    if (*rc) { snprintf(err, cap, "install 0x%08X", (unsigned)*rc); return -1; }
    return 0;
}

int plat_appinst_uninstall(const char *titleid, int *rc, char *err, size_t cap) {
    *rc = 0;
    if (appinst_init(rc, err, cap)) return -1;
    int (*un)(const char *) = (int (*)(const char *))ps5_dsym(APPINST, "sceAppInstUtilAppUnInstall", 0);
    if (!un) { snprintf(err, cap, "resolve sceAppInstUtilAppUnInstall"); return -1; }
    *rc = un(titleid);
    lg("shortcut: AppUnInstall %s -> 0x%08X", titleid, (unsigned)*rc);
    if (*rc) { snprintf(err, cap, "uninstall 0x%08X", (unsigned)*rc); return -1; }
    return 0;
}
