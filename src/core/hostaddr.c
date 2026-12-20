/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "hostaddr.h"
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

int hostaddr_ip(char *out, size_t cap) {
    const char *env = getenv("PS5DASH_HOST_IP");
    if (env && *env) { snprintf(out, cap, "%s", env); return 1; }
    struct ifaddrs *ifs = NULL;
    int found = 0;
    out[0] = 0;
    if (!getifaddrs(&ifs)) {
        for (struct ifaddrs *i = ifs; i && !found; i = i->ifa_next) {
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
            struct in_addr a = ((struct sockaddr_in *)i->ifa_addr)->sin_addr;
            if ((ntohl(a.s_addr) >> 24) == 127 || !a.s_addr) continue;
            found = inet_ntop(AF_INET, &a, out, (socklen_t)cap) != NULL;
        }
        freeifaddrs(ifs);
    }
    if (!found) snprintf(out, cap, "127.0.0.1");
    return found;
}
