/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Probe report: thread-safe store of spike results + JSON document for "Download report". */
#ifndef PS5DASH_REPORT_H
#define PS5DASH_REPORT_H
#include "json.h"

#define REPORT_MAX_ITEMS 24
#define REPORT_SCHEMA 1

const char *report_status_name(int st);      /* 0 PASS 1 FAIL 2 SKIP 3 TIMEOUT 4 ERROR */
enum { REPORT_TIMEOUT = 3, REPORT_ERROR = 4 };
void report_reset(void);
/* stores/replaces item id; data_json must be valid JSON (else stored as null + status ERROR); returns 0 */
int report_set(const char *id, int status, long ms, const char *data_json);
/* client part (S3/S4/S5 + owner answers) for slot 0 = PS5 browser, 1 = other device (phone/PC);
   json must be a valid JSON object; returns -1 if invalid */
int report_set_client(int slot, const char *json, size_t len);
/* {"schema":1,"app":..,"version":..,"platform":..,"port":..,"sysinfo":..,"items":{id:{status,ms,data}},"client":{"ps5":..,"other":..},"log":".."} */
void report_build(jbuf_t *j, const char *version, int port, const char *sysinfo_json, int with_log);
/* JSON of one item: {"id":..,"status":..,"ms":..,"data":..} */
void report_item_json(jbuf_t *j, const char *id, int status, long ms, const char *data_json);
#endif
