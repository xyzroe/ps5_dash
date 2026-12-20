/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ui-fixes-2 host unit tests: server-side file picker (path rules, symlinks, types), config schema 2 migration
   (removed photos -> default pattern), pattern scale and header colour validation. */
#include "../src/core/config.h"
#include "../src/core/fspick.h"
#include "../src/core/json.h"
#include "../src/core/jsonp.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static char T[PATH_MAX];
static void mk(const char *rel) { char p[PATH_MAX]; snprintf(p, sizeof p, "%s/%s", T, rel); mkdir(p, 0755); }
static void wr(const char *rel, const char *s) { char p[PATH_MAX]; snprintf(p, sizeof p, "%s/%s", T, rel); FILE *f = fopen(p, "w"); fputs(s, f); fclose(f); }
static void ln(const char *target, const char *rel) { char p[PATH_MAX]; snprintf(p, sizeof p, "%s/%s", T, rel); symlink(target, p); }

static void test_fspick(void) {
    char tmpl[] = "/tmp/ps5dash-fsp-XXXXXX", r[PATH_MAX], n[FSPICK_PATH_MAX], p[PATH_MAX], q[PATH_MAX];
    CHECK(mkdtemp(tmpl) != NULL);
    CHECK(realpath(tmpl, T) != NULL);     /* /tmp is a symlink on macOS */
    mk("usb0"); mk("usb0/pics"); mk("secret"); mk("usb0/.hidden");
    wr("usb0/pics/a.JPG", "x"); wr("secret/s.jpg", "x");
    char out[PATH_MAX]; snprintf(out, sizeof out, "%s/secret", T);
    ln(out, "usb0/escape");                       /* symlink pointing outside the root */
    ln("pics", "usb0/inside");                    /* symlink staying inside */
    char root[PATH_MAX]; snprintf(root, sizeof root, "%s/usb0", T);
    const char *roots[] = { root };
    fspick_set_roots(roots, 1);

    snprintf(p, sizeof p, "%s/pics/", root);
    CHECK(fspick_check(p, n, sizeof n) == FSP_OK && n[strlen(n) - 1] == 's');       /* trailing slash stripped */
    CHECK(fspick_check("relative/x", n, sizeof n) == FSP_BADPATH);
    CHECK(fspick_check("", n, sizeof n) == FSP_BADPATH);
    snprintf(p, sizeof p, "%s/../secret", root);   CHECK(fspick_check(p, n, sizeof n) == FSP_BADPATH);
    snprintf(p, sizeof p, "%s/./pics", root);      CHECK(fspick_check(p, n, sizeof n) == FSP_BADPATH);
    snprintf(p, sizeof p, "%s//pics", root);       CHECK(fspick_check(p, n, sizeof n) == FSP_BADPATH);
    snprintf(p, sizeof p, "%s/pi\ncs", root);      CHECK(fspick_check(p, n, sizeof n) == FSP_BADPATH);
    snprintf(p, sizeof p, "%s\\pics", root);       CHECK(fspick_check(p, n, sizeof n) == FSP_BADPATH);
    snprintf(p, sizeof p, "%s/secret", T);         CHECK(fspick_check(p, n, sizeof n) == FSP_OUTSIDE);
    snprintf(p, sizeof p, "%sX", root);            CHECK(fspick_check(p, n, sizeof n) == FSP_OUTSIDE);   /* prefix, not a child */
    CHECK(fspick_check("/etc", n, sizeof n) == FSP_OUTSIDE);
    char longp[FSPICK_PATH_MAX + 10]; memset(longp, 'a', sizeof longp); longp[0] = '/'; longp[sizeof longp - 1] = 0;
    CHECK(fspick_check(longp, n, sizeof n) == FSP_BADPATH);

    snprintf(p, sizeof p, "%s/escape", root);      CHECK(fspick_resolve(p, r, sizeof r) == FSP_OUTSIDE);
    snprintf(p, sizeof p, "%s/escape/s.jpg", root); CHECK(fspick_resolve(p, r, sizeof r) == FSP_OUTSIDE);
    snprintf(p, sizeof p, "%s/inside/a.JPG", root); snprintf(q, sizeof q, "%s/pics/a.JPG", root);
    CHECK(fspick_resolve(p, r, sizeof r) == FSP_OK && !strcmp(r, q));
    snprintf(p, sizeof p, "%s/nope", root);        CHECK(fspick_resolve(p, r, sizeof r) == FSP_MISSING);
    CHECK(fspick_resolve(root, r, sizeof r) == FSP_OK);

    CHECK(fspick_is_picture("a.JPG") && fspick_is_picture("b.jpeg") && fspick_is_picture("c.Png"));
    CHECK(!fspick_is_picture("a.gif") && !fspick_is_picture(".png") && !fspick_is_picture("png") && !fspick_is_picture("x.jpg.exe"));
    char cmd[PATH_MAX + 16]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", T); CHECK(system(cmd) == 0);
}

static void test_config(void) {
    char err[200];
    cfg_t *c = malloc(sizeof *c);
    /* schema 1 with a removed photo -> schema 2, default pattern, new fields with defaults */
    const char *v1 = "{\"schema_version\":1,\"settings\":{\"background\":{\"kind\":\"builtin\",\"value\":\"bokeh\",\"dim\":0.3}}}";
    jnode_t *nd = jp_parse(v1, strlen(v1), NULL, 0);
    CHECK(cfg_migrate(nd) == 1 && jp_num(nd, "schema_version", 0) == 2);
    CHECK(cfg_from_json(c, nd, err, sizeof err) == 0);
    CHECK(!strcmp(c->s.bg_kind, "pattern") && !strcmp(c->s.bg_value, CFG_DEFAULT_PATTERN));
    CHECK(c->s.bg_scale == 100 && !strcmp(c->s.header_color, "auto"));
    jp_free(nd);
    /* other v1 backgrounds survive */
    const char *v1u = "{\"schema_version\":1,\"settings\":{\"background\":{\"kind\":\"upload\",\"value\":\"b3.jpg\"}}}";
    nd = jp_parse(v1u, strlen(v1u), NULL, 0);
    CHECK(cfg_from_json(c, nd, err, sizeof err) == 0 && !strcmp(c->s.bg_value, "b3.jpg"));
    jp_free(nd);
#define PUT(js) ({ jnode_t *n_ = jp_parse(js, strlen(js), NULL, 0); int r_ = cfg_settings_from_json(&c->s, n_, 1, err, sizeof err); jp_free(n_); r_; })
    CHECK(PUT("{\"background\":{\"scale\":250}}") == 0 && c->s.bg_scale == 250);
    CHECK(PUT("{\"background\":{\"scale\":49}}") != 0 && PUT("{\"background\":{\"scale\":301}}") != 0);
    CHECK(PUT("{\"background\":{\"scale\":1.5}}") != 0);
    CHECK(PUT("{\"header_color\":\"#A0b1C2\"}") == 0 && !strcmp(c->s.header_color, "#A0b1C2"));
    CHECK(PUT("{\"header_color\":\"auto\"}") == 0 && !strcmp(c->s.header_color, "auto"));
    CHECK(PUT("{\"header_color\":\"red\"}") != 0 && PUT("{\"header_color\":\"#12345\"}") != 0 && PUT("{\"header_color\":null}") != 0);
    CHECK(PUT("{\"background\":{\"kind\":\"photo\",\"value\":\"x\"}}") != 0);
    CHECK(PUT("{\"background\":{\"kind\":\"pattern\",\"value\":\"hex\",\"scale\":150},\"header_color\":\"#ffffff\"}") == 0);
    jbuf_t j; jb_init(&j); cfg_settings_json(&j, &c->s);
    CHECK(strstr(j.buf, "\"scale\":150") && strstr(j.buf, "\"header_color\":\"#ffffff\""));
    jb_free(&j);
    /* newer schema stays refused */
    nd = jp_parse("{\"schema_version\":3}", 20, NULL, 0); CHECK(cfg_migrate(nd) == -2); jp_free(nd);
    free(c);
}

int main(void) {
    test_fspick();
    test_config();
    printf("test_ui2: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
