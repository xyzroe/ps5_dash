/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netif.h"
#include "log.h"
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static in_addr_t g_addr;
static int g_read, g_fallback = 1;
static char g_name[32];

static int rank(const char *name) {
    if (!strncmp(name, "eth", 3) || !strncmp(name, "en", 2)) return 3;
    if (!strncmp(name, "wlan", 4) || !strncmp(name, "wl", 2)) return 2;
    return 1;
}

int netif_refresh(void) {
    in_addr_t best = htonl(INADDR_LOOPBACK);
    int best_rank = 0;
    char best_name[32] = "lo";
    const char *env = getenv("PS5DASH_NETIF_IP");
    struct in_addr ea;
    if (env && *env && inet_pton(AF_INET, env, &ea) == 1) { best = ea.s_addr; best_rank = 9; snprintf(best_name, sizeof best_name, "env"); }
    struct ifaddrs *ifs = NULL;
    if (best_rank == 0 && !getifaddrs(&ifs)) {
        for (struct ifaddrs *i = ifs; i; i = i->ifa_next) {
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP)) continue;
            if (i->ifa_flags & IFF_LOOPBACK) continue;
            in_addr_t a = ((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr;
            unsigned h = ntohl(a);
            if ((h >> 24) == 127 || (h >> 16) == 0xA9FE || h == 0) continue;   /* loopback, link-local */
            int r = rank(i->ifa_name ? i->ifa_name : "");
            if (r > best_rank) { best_rank = r; best = a; snprintf(best_name, sizeof best_name, "%s", i->ifa_name ? i->ifa_name : "?"); }
        }
        freeifaddrs(ifs);
    }
    pthread_mutex_lock(&mu);
    int changed = !g_read || best != g_addr;
    g_addr = best; g_fallback = best_rank == 0; g_read = 1;
    snprintf(g_name, sizeof g_name, "%s", best_name);
    pthread_mutex_unlock(&mu);
    if (changed) {
        char ip[INET_ADDRSTRLEN]; struct in_addr x = { best };
        inet_ntop(AF_INET, &x, ip, sizeof ip);
        lg("netif: %s (%s)%s", ip, best_name, best_rank ? "" : " - no network, loopback fallback");
    }
    return changed;
}

static void ensure(void) {
    pthread_mutex_lock(&mu); int r = g_read; pthread_mutex_unlock(&mu);
    if (!r) netif_refresh();
}

in_addr_t netif_addr(void) { ensure(); pthread_mutex_lock(&mu); in_addr_t a = g_addr; pthread_mutex_unlock(&mu); return a; }
int netif_is_fallback(void) { ensure(); pthread_mutex_lock(&mu); int f = g_fallback; pthread_mutex_unlock(&mu); return f; }

int netif_ip(char *out, size_t cap) {
    struct in_addr x = { netif_addr() };
    char ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &x, ip, sizeof ip);
    snprintf(out, cap, "%s", ip);
    return !netif_is_fallback();
}

void netif_sockaddr(struct sockaddr_in *a, int port) {
    memset(a, 0, sizeof *a);
    a->sin_family = AF_INET;
    a->sin_port = htons((unsigned short)port);
    a->sin_addr.s_addr = netif_addr();
}
