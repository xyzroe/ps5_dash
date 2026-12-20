/* SPDX-License-Identifier: GPL-3.0-or-later */
/* X2 (experimental): NVMe SMART / Health log (GET LOG PAGE 0x02) via NVME_PASSTHROUGH_CMD on /dev/nvme*.
   Read-only admin command, device opened O_RDONLY; the driver may refuse (EPERM/EACCES/ENOTTY) - that is reported.
   USB disks: CAM/SAT passthrough is NOT attempted (only /dev/xpt0 and /dev/pass* presence is reported). */
#include "hw.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#ifdef __PROSPERO__
#include <sys/ioctl.h>
#include <dev/nvme/nvme.h>

static uint64_t le(const uint8_t *p, int n) { uint64_t v = 0; for (int i = n - 1; i >= 0; i--) v = v << 8 | p[i]; return v; }

static void one(jbuf_t *j, const char *dev, int *ok) {
    char path[64], call[96];
    snprintf(path, sizeof path, "/dev/%s", dev);
    snprintf(call, sizeof call, "nvme_smart:%s", dev);
    jb_key(j, dev); jb_obj_begin(j);
    if (hw_call_begin(call)) { jb_kv_str(j, "skipped", "crashed before"); jb_obj_end(j); return; }
    int fd = open(path, O_RDONLY);
    if (fd < 0) { hw_call_end(); jb_kv_int(j, "open_errno", errno); jb_obj_end(j); return; }
    static uint8_t page[512];
    memset(page, 0, sizeof page);
    struct nvme_pt_command pt;
    memset(&pt, 0, sizeof pt);
    pt.cmd.opc = NVME_OPC_GET_LOG_PAGE;
    pt.cmd.nsid = 0xffffffffu;
    pt.cmd.cdw10 = ((uint32_t)(sizeof page / 4 - 1) << 16) | 0x02;   /* NUMDL | LID 2 */
    pt.buf = page; pt.len = sizeof page; pt.is_read = 1;
    int rc = ioctl(fd, NVME_PASSTHROUGH_CMD, &pt);
    int e = errno;
    close(fd);
    hw_call_end();
    jb_kv_int(j, "ioctl_rc", rc);
    if (rc) { jb_kv_int(j, "errno", e); jb_obj_end(j); return; }
    jb_kv_int(j, "cpl_status", (long long)*(uint16_t *)((char *)&pt.cpl + 14));
    jb_kv_int(j, "critical_warning", page[0]);
    jb_kv_int(j, "temperature_c", (long long)le(page + 1, 2) - 273);
    jb_kv_int(j, "available_spare_pct", page[3]);
    jb_kv_int(j, "spare_threshold_pct", page[4]);
    jb_kv_int(j, "percentage_used", page[5]);
    jb_kv_int(j, "data_units_read_512k", (long long)le(page + 32, 8));
    jb_kv_int(j, "data_units_written_512k", (long long)le(page + 48, 8));
    jb_kv_int(j, "power_cycles", (long long)le(page + 112, 8));
    jb_kv_int(j, "power_on_hours", (long long)le(page + 128, 8));
    jb_kv_int(j, "unsafe_shutdowns", (long long)le(page + 144, 8));
    jb_kv_int(j, "media_errors", (long long)le(page + 160, 8));
    jb_kv_int(j, "error_log_entries", (long long)le(page + 176, 8));
    jb_key(j, "temp_sensors_c"); jb_arr_begin(j);
    for (int i = 0; i < 8; i++) { uint64_t k = le(page + 200 + i * 2, 2); if (k) { jb_val_comma(j); jb_printf(j, "%lld", (long long)k - 273); } }
    jb_arr_end(j);
    (*ok)++;
    jb_obj_end(j);
}
#endif

int hw_step_nvme(jbuf_t *j) {
    int ok = 0, found = 0;
    jb_obj_begin(j);
    DIR *d = opendir("/dev");
    jb_key(j, "cam"); jb_arr_begin(j);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) if (!strcmp(e->d_name, "xpt0") || !strncmp(e->d_name, "pass", 4)) { jb_val_comma(j); jb_str(j, e->d_name); }
        closedir(d);
    }
    d = opendir("/dev");
    jb_arr_end(j);
    jb_kv_str(j, "cam_note", "ATA SMART over SAT passthrough not attempted (not implemented: needs CAM ccb ioctls)");
    jb_key(j, "nvme"); jb_obj_begin(j);
#ifdef __PROSPERO__
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && found < 4) {
            /* controller nodes only: nvme0, nvme1 (not nvme0ns1) */
            const char *n = e->d_name;
            if (strncmp(n, "nvme", 4) || !n[4] || strchr(n + 4, 'n')) continue;
            found++;
            one(j, n, &ok);
        }
    }
#endif
    jb_obj_end(j);
    if (d) closedir(d);
    jb_kv_int(j, "controllers", found);
    jb_obj_end(j);
#ifdef __PROSPERO__
    return ok ? HW_PASS : HW_FAIL;
#else
    (void)ok;
    return HW_SKIP;
#endif
}
