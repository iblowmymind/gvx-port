/* applets.c - see applets.h.  main() is in gvxapplets.c. */
#include "applets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AVAIL_MAX 2097151L   /* KB: GlobalView's logon takes a larger "available" for none */

/* a "Name:   123 kB" figure of /proc/meminfo; -1 when missing */
static long mi(const char *t, const char *name)
{
    size_t l = strlen(name);
    for (const char *p = t; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL)
        if (!strncmp(p, name, l) && p[l] == ':') return strtol(p + l + 1, NULL, 10);
    return -1;
}

int applet_swap_figures(long mt, long ma, long st, long sf, int list, char *out, size_t n)
{
    if (list)
        return snprintf(out, n, "swapfile             dev  swaplo blocks   free\n/dev/swap            0,0      16 %ld %ld\n",
                        st * 2, sf * 2);
    long used = (mt - ma) + (st - sf), avail = ma + sf;
    if (used < 0) used = 0;
    if (avail > AVAIL_MAX) avail = AVAIL_MAX;
    return snprintf(out, n, "total: %ldk bytes allocated + %ldk reserved = %ldk used, %ldk available\n", used * 3 / 4,
                    used / 4, used, avail);
}

int applet_swap_linux(const char *t, int list, char *out, size_t n)
{
    long mt = mi(t, "MemTotal"), ma = mi(t, "MemAvailable"), mf = mi(t, "MemFree"), c = mi(t, "Cached");
    long st = mi(t, "SwapTotal"), sf = mi(t, "SwapFree");
    if (mt < 0) return -1;
    if (ma < 0) ma = (mf < 0 ? 0 : mf) + (c < 0 ? 0 : c);
    if (st < 0) st = 0;
    if (sf < 0) sf = 0;
    return applet_swap_figures(mt, ma, st, sf, list, out, n);
}

int applet_psrinfo(int n, char *out, size_t size)
{
    size_t o = 0;
    out[0] = 0;
    for (int i = 0; i < n && o < size; i++) o += (size_t)snprintf(out + o, size - o, "%d\ton-line   since 01/01/98 00:00:00\n", i);
    return (int)o;
}

static const char *idname(const char *(*name)(long, int), long id, int group, char *buf, size_t n)
{
    const char *s = name ? name(id, group) : NULL;
    if (s) return s;
    snprintf(buf, n, "%ld", id);
    return buf;
}

int applet_ipcs_linux(const char *shm, const char *sem, const char *(*name)(long, int), const char *date, char *out, size_t n)
{
    size_t o = 0;
#define PUT(...) do { if (o < n) o += (size_t)snprintf(out + o, n - o, __VA_ARGS__); } while (0)
    PUT("IPC status from <running system> as of %s\n", date);
    PUT("T         ID      KEY        MODE        OWNER    GROUP\n");
    PUT("Shared Memory:\n");
    for (int pass = 0; pass < 2; pass++) {
        const char *t = pass ? sem : shm;
        if (pass) PUT("Semaphores:\n");
        if (!t) continue;
        const char *l = strchr(t, '\n');   /* (the header line) */
        while (l && *++l) {
            long v[10] = {0};
            int k = sscanf(l, "%ld %ld %ld %ld %ld %ld %ld %ld %ld", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8]);
            char u[32], g[32];
            if (!pass && k >= 9)    /* key shmid perms size cpid lpid nattch uid gid */
                PUT("m %ld 0x%08lx --rw-rw-rw- %s %s %ld\n", v[1], (unsigned long)v[0] & 0xffffffffUL,
                    idname(name, v[7], 0, u, sizeof u), idname(name, v[8], 1, g, sizeof g), v[3]);
            else if (pass && k >= 6)   /* key semid perms nsems uid gid */
                PUT("s %ld 0x%08lx --ra-ra-ra- %s %s %ld\n", v[1], (unsigned long)v[0] & 0xffffffffUL,
                    idname(name, v[4], 0, u, sizeof u), idname(name, v[5], 1, g, sizeof g), v[3]);
            l = strchr(l, '\n');
        }
    }
#undef PUT
    return (int)(o < n ? o : n - 1);
}
