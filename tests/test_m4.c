/* SPDX-License-Identifier: GPL-3.0-or-later */
/* M4 host unit tests: Payload Manager reply parsing, action rules without a PM, upload validation, settings. */
#include "../src/core/config.h"
#include "../src/core/http.h"
#include "../src/core/jsonp.h"
#include "../src/core/media.h"
#include "../src/core/pldmgr.h"
#include "../src/core/pstop.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* api.c is linked for its symbols; media.c calls this */
static void test_pm_parse(void) {
    pm_status_t st; memset(&st, 0, sizeof st);
    const char *ok = "{\"ok\":true,\"id\":\"x\",\"installed\":true,\"slots\":[{\"slot\":\"repo/x@1\",\"kind\":\"repo\","
                     "\"installed_version\":\"v1\",\"latest_version\":\"v2\",\"update_available\":true}]}";
    CHECK(pldmgr_parse_status(ok, &st) == 0);
    CHECK(st.installed == 1 && st.nslots == 1);
    CHECK(!strcmp(st.slots[0].slot, "repo/x@1") && !strcmp(st.slots[0].kind, "repo"));
    CHECK(pldmgr_parse_status("{\"ok\":true,\"installed\":false,\"slots\":[]}", &st) == 0 && !st.installed && !st.nslots);
    CHECK(pldmgr_parse_status("{\"ok\":false,\"error\":\"api_disabled\"}", &st) == -1 && !strcmp(st.error, "api_disabled"));
    CHECK(pldmgr_parse_status("<html>", &st) == -1 && !strcmp(st.error, "bad_reply"));
    /* more slots than we keep */
    char big[2048] = "{\"ok\":true,\"installed\":true,\"slots\":[";
    for (int i = 0; i < 6; i++) strcat(big, i ? ",{\"slot\":\"s\"}" : "{\"slot\":\"s\"}");
    strcat(big, "]}");
    CHECK(pldmgr_parse_status(big, &st) == 0 && st.nslots == PM_MAX_SLOTS);
    char v[24]; int api = -1, en = -1;
    CHECK(pldmgr_parse_info("{\"ok\":true,\"version\":\"0.6.5\",\"api\":1,\"enabled\":false}", v, sizeof v, &api, &en) == 0);
    CHECK(!strcmp(v, "0.6.5") && api == 1 && en == 0);
    CHECK(pldmgr_parse_info("{\"ok\":false}", v, sizeof v, &api, &en) == -1);
    char code[24];
    pldmgr_parse_error("{\"ok\":false,\"error\":\"busy\"}", code, sizeof code); CHECK(!strcmp(code, "busy"));
    pldmgr_parse_error("{\"ok\":true}", code, sizeof code); CHECK(!code[0]);
    char enc[64]; pldmgr_urlenc("repo/ftp srv@1a~", enc, sizeof enc); CHECK(!strcmp(enc, "repo%2Fftp%20srv%401a~"));
    /* without a PM answer every action is 503 */
    char task[16]; const char *err = NULL;
    CHECK(pldmgr_launch("sig:x", "x", 0, "", task, sizeof task, &err) == 503 && !strcmp(err, "pm_unavailable"));
    CHECK(pldmgr_launch("sig:x", "", 0, "", task, sizeof task, &err) == 409 && !strcmp(err, "no_pm_id"));
    int l = 1; jbuf_t j; jb_init(&j);
    pldmgr_tile_json(&j, "x", 0, &l); CHECK(!l && strstr(j.buf, "\"known\":false") && !strstr(j.buf, "version"));
    jb_free(&j); jb_init(&j);
    pldmgr_tile_json(&j, "", 0, &l); CHECK(!strcmp(j.buf, "null"));
    jb_free(&j);
}

static void test_pm_catalog(void) {
    static pm_cat_t c[8];
    const char *multi = "{\"sources\":[{\"id\":\"default\",\"icons_revision\":\"r\",\"payloads\":["
        "{\"id\":\"ftpsrv\",\"name\":\"FTP server\",\"icon_key\":\"k1\",\"source_id\":\"default\"},"
        "{\"id\":\"bad id that is far too long for the payload manager id field xx\"},"
        "{\"id\":\"noicon\",\"name\":\"N\",\"icon_key\":\"../x\"}]},"
        "{\"id\":\"src2\",\"payloads\":[{\"id\":\"ftpsrv\",\"name\":\"dup\"},{\"id\":\"kstuff\",\"icon_key\":\"k2\"}]}]}";
    int n = pldmgr_parse_catalog(multi, c, 8);
    CHECK(n == 3 && !strcmp(c[0].id, "ftpsrv") && !strcmp(c[0].icon_key, "k1") && !strcmp(c[0].source, "default"));
    CHECK(!strcmp(c[1].id, "noicon") && !c[1].icon_key[0]);                   /* invalid key dropped */
    CHECK(!strcmp(c[2].id, "kstuff") && !strcmp(c[2].source, "src2") && !strcmp(c[2].name, "kstuff"));
    CHECK(pldmgr_parse_catalog("{\"payloads\":[{\"id\":\"a\"}]}", c, 8) == 1 && !strcmp(c[0].source, "default"));
    CHECK(pldmgr_parse_catalog("<html>", c, 8) == -1);
    static unsigned char buf[4096]; size_t len = 0;
    const char *icons = "{\"icons\":{\"k1\":\"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAACAAAAAQCAIAAAAAAAAAAAAAAElFTkSuQmCC\",\"k2\":\"data:image/svg+xml;base64,PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciPjxzY3JpcHQ+eDwvc2NyaXB0Pjwvc3ZnPg==\","
                        "\"k3\":\"data:image/svg+xml;base64,PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSI4IiBoZWlnaHQ9IjgiPjxyZWN0IHdpZHRoPSI4IiBoZWlnaHQ9IjgiLz48L3N2Zz4=\",\"k4\":\"data:image/png;base64,AAAA\",\"k5\":\"data:text/html;base64,AAAA\"}}";
    CHECK(pldmgr_find_icon(icons, "k1", buf, sizeof buf, &len) == MT_PNG && len == 45 && buf[1] == 'P');
    CHECK(pldmgr_find_icon(icons, "k2", buf, sizeof buf, &len) == MT_NONE && !len);   /* script in SVG */
    CHECK(pldmgr_find_icon(icons, "k3", buf, sizeof buf, &len) == MT_SVG);
    CHECK(pldmgr_find_icon(icons, "k4", buf, sizeof buf, &len) == MT_NONE);           /* not an image */
    CHECK(pldmgr_find_icon(icons, "k5", buf, sizeof buf, &len) == MT_NONE);           /* not data:image */
    CHECK(pldmgr_find_icon(icons, "k9", buf, sizeof buf, &len) == MT_NONE);
    CHECK(pldmgr_find_icon(icons, "k1", buf, 11, &len) == MT_NONE);                   /* over the cap */
    CHECK(pldmgr_find_icon(icons, "../k1", buf, sizeof buf, &len) == MT_NONE);
}

static void test_pstop(void) {
    int pids[] = { 1, 50, 51, 52, 60, 61, 62, 63, 64, 65, 66, 67 };
    char names[][PLAT_COMM_MAX] = { "init", "SceShellCore", "transmission", "ps5-dash.elf", "pldmgr.elf", "sceSysCore",
                                    "web-file-mgr", "elfldr.elf", "mini-syscore.elf", "transmission", "foo", "bar" };
    int out[PSTOP_MAX];
    CHECK(pstop_select("^transmission", pids, names, 11, 999, out) == 2 && out[0] == 51 && out[1] == 65);
    CHECK(pstop_select("^transmission", pids, names, 11, 51, out) == 1 && out[0] == 65);        /* never self */
    CHECK(pstop_select("^pldmgr", pids, names, 11, 999, out) == 0);                             /* PM protected */
    CHECK(pstop_select("^Sce", pids, names, 11, 999, out) == 0 && pstop_select("^sce", pids, names, 11, 999, out) == 0);
    CHECK(pstop_select("^ps5-dash", pids, names, 11, 999, out) == 0);
    CHECK(pstop_select("^mini", pids, names, 11, 999, out) == 0 && pstop_select("^init", pids, names, 11, 999, out) == 0);
    CHECK(pstop_select("transmission", pids, names, 11, 999, out) == -1);                      /* not anchored */
    CHECK(pstop_select("^.", pids, names, 11, 999, out) == -1 && pstop_select("", pids, names, 11, 999, out) == -1);
    CHECK(pstop_select("^.*", pids, names, 12, 999, out) == -1);                                /* > PSTOP_MAX */
    CHECK(pstop_select("^elfldr", pids, names, 12, 999, out) == 0);                            /* the loader is protected */
    CHECK(pstop_select("^nothing", pids, names, 11, 999, out) == 0);
}

static void test_media(void) {
    int w, h;
    static const unsigned char png[] = { 0x89,'P','N','G',13,10,26,10, 0,0,0,13,'I','H','D','R', 0,0,0,32, 0,0,0,16, 8,2,0,0,0, 0,0,0,0,
                                         0,0,0,0,'I','E','N','D', 0xae,0x42,0x60,0x82 };
    CHECK(media_sniff(png, sizeof png, &w, &h) == MT_PNG && w == 32 && h == 16);
    CHECK(media_sniff(png, sizeof png - 8, &w, &h) == MT_NONE);           /* truncated */
    static const unsigned char jpg[] = { 0xff,0xd8,0xff,0xe0, 0,4,0,0, 0xff,0xc0, 0,11, 8, 0,100, 0,200, 3, 0,0,0,0,0,0,0 };
    CHECK(media_sniff(jpg, sizeof jpg, &w, &h) == MT_JPEG && w == 200 && h == 100);
    const char *svg = "\xef\xbb\xbf <?xml version=\"1.0\"?><!-- c --><svg viewBox=\"0 0 1 1\"></svg>";
    CHECK(media_sniff((const unsigned char *)svg, strlen(svg), &w, &h) == MT_SVG);
    CHECK(media_sniff((const unsigned char *)"<html><svg>", 11, &w, &h) == MT_NONE);
    CHECK(media_sniff((const unsigned char *)"GIF89a......", 12, &w, &h) == MT_NONE);
#define SAFE(s) media_svg_safe(s, strlen(s))
    CHECK(SAFE("<svg><use href=\"#a\"/><rect fill=\"url(#g)\" style=\"opacity:.5\"/></svg>"));
    CHECK(!SAFE("<svg><SCRIPT>x</SCRIPT></svg>"));
    CHECK(!SAFE("<svg onload=\"x\"></svg>"));
    CHECK(!SAFE("<svg>\n<g\tonclick = 'x'/></svg>"));
    CHECK(!SAFE("<svg><a xlink:href=\"javascript:x\"/></svg>"));
    CHECK(!SAFE("<svg><image href='http://e/x.png'/></svg>"));
    CHECK(!SAFE("<svg><rect fill=\"url( 'http://e/#x')\"/></svg>"));
    CHECK(!SAFE("<!DOCTYPE svg [<!ENTITY x \"y\">]><svg/>"));
    CHECK(!SAFE("<svg><foreignObject/></svg>"));
    CHECK(SAFE("<svg><text>button</text></svg>"));   /* "on" inside words is fine */
    CHECK(media_name_ok("u1.png", 'u') && media_name_ok("u12.svg", 'u') && media_name_ok("b3.jpg", 'b'));
    CHECK(!media_name_ok("u1.jpg", 'u') && !media_name_ok("b1.svg", 'b') && !media_name_ok("../u1.png", 'u'));
    CHECK(!media_name_ok("u.png", 'u') && !media_name_ok("u1.png/..", 'u') && !media_name_ok("u1.png.svg", 'u') && !media_name_ok("b1", 'b'));
    CHECK(!media_name_ok("u12345678.png", 'u'));
}

static void test_settings(void) {
    char err[160];
    cfg_t *c = malloc(sizeof *c); cfg_defaults(c);
    CHECK(c->s.bg_blur == 0 && c->s.tile_alpha == 92);
#define PUT(js) ({ jnode_t *n = jp_parse(js, strlen(js), NULL, 0); int r_ = cfg_settings_from_json(&c->s, n, 1, err, sizeof err); jp_free(n); r_; })
    CHECK(PUT("{\"background\":{\"kind\":\"pattern\",\"value\":\"hex\",\"blur\":8},\"tile_alpha\":60}") == 0);
    CHECK(c->s.bg_blur == 8 && c->s.tile_alpha == 60 && !strcmp(c->s.bg_value, "hex"));
    CHECK(PUT("{\"background\":{\"blur\":21}}") != 0);
    CHECK(PUT("{\"tile_alpha\":39}") != 0);
    CHECK(PUT("{\"background\":{\"kind\":\"upload\",\"value\":\"../../etc/x.jpg\"}}") != 0);
    CHECK(PUT("{\"background\":{\"kind\":\"upload\",\"value\":\"b2.png\"}}") == 0);
    CHECK(PUT("{\"background\":{\"kind\":\"builtin\",\"value\":\"Bokeh.JPG\"}}") == 0 && !strcmp(c->s.bg_kind, "pattern") && !strcmp(c->s.bg_value, CFG_DEFAULT_PATTERN));
    CHECK(PUT("{\"background\":{\"kind\":\"color\",\"value\":\"#12ab9f\"}}") == 0);
    CHECK(PUT("{\"background\":{\"kind\":\"color\",\"value\":\"red\"}}") != 0);
    jbuf_t j; jb_init(&j); cfg_settings_json(&j, &c->s);
    CHECK(strstr(j.buf, "\"blur\":8") && strstr(j.buf, "\"tile_alpha\":60"));
    jb_free(&j); free(c);
    CHECK(http_body_limit("/api/v1/background") == 4u * 1024 * 1024 && http_body_limit("/api/v1/icons") == 256u * 1024);
    CHECK(http_body_limit("/api/v1/import") == 1024u * 1024 && http_body_limit("/api/v1/tiles") == HTTP_MAX_BODY);
    http_req_t r;
    const char *big = "POST /api/v1/icons HTTP/1.1\r\nHost: x\r\nContent-Length: 262145\r\n\r\n";
    CHECK(http_parse_request(big, strlen(big), &r) == -3);
    const char *okr = "POST /api/v1/background HTTP/1.1\r\nHost: x\r\nContent-Length: 4194304\r\n\r\n";
    CHECK(http_parse_request(okr, strlen(okr), &r) > 0);
}

int main(void) {
    test_pm_parse();
    test_pm_catalog();
    test_pstop();
    test_media();
    test_settings();
    printf("test_m4: %d checks, %d failed\n", g_n, g_fail);
    return g_fail != 0;
}
