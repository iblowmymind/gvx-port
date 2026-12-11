/* applets.c - the output formats of gvsh's Solaris commands (see applets.h) */
#include "applets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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

/* ------------------------------------------------------------------ uname */
int applet_uname(const char *opts, const char *node, char *out, size_t n)
{
    /* the order uname -a prints them in */
    static const struct { char c; const char *v; } f[] = {
        {'s', "SunOS"}, {'n', NULL}, {'r', "5.6"}, {'v', "Generic_105181-05"}, {'m', "sun4u"}, {'p', "sparc"},
        {'i', "SUNW,Ultra-1"},
    };
    int all = strchr(opts, 'a') != NULL;
    size_t o = 0;
    out[0] = 0;
    int any = 0;
    for (unsigned i = 0; i < sizeof f / sizeof *f; i++) {
        if (!all && !strchr(opts, f[i].c) && (*opts || f[i].c != 's')) continue;
        if (o < n) o += (size_t)snprintf(out + o, n - o, "%s%s", any ? " " : "", f[i].v ? f[i].v : node);
        any = 1;
    }
    if (o < n) o += (size_t)snprintf(out + o, n - o, "\n");
    return (int)(o < n ? o : n - 1);
}

/* ------------------------------------------------------------------ lpstat, cancel */
static int is_printer(const char *name, const char *const *pr, int np)
{
    for (int i = 0; i < np; i++) if (!strcmp(name, pr[i])) return 1;
    return 0;
}

#define APPEND(...) do { if (o < n) o += (size_t)snprintf(out + o, n - o, __VA_ARGS__); } while (0)
int applet_lpstat(int argc, char **argv, const char *const *pr, int np, const char *date, int *status, char *out, size_t n)
{
    size_t o = 0;
    out[0] = 0;
    *status = 0;
    /* no option, -o and -u list the queued requests, of which there are none; a list after
       -a, -p, -v ("a,b", "a b", "all") picks printers */
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) continue;
        for (const char *c = a + 1; *c; c++) {
            char k = *c;
            const char *list = NULL;
            if (strchr("apvou", k)) {
                if (c[1]) list = c + 1;
                else if (i + 1 < argc && argv[i + 1][0] != '-') list = argv[++i];
            }
            if (k == 'r' || k == 's' || k == 't') APPEND("scheduler is running\n");
            if (k == 'd' || k == 's' || k == 't') {
                if (np) APPEND("system default destination: %s\n", pr[0]);
                else APPEND("no system default destination\n");
            }
            if (k == 'a' || k == 'p' || k == 'v' || k == 's' || k == 't') {
                char names[1024];
                const char *want[64];
                int nw = 0;
                if (list && *list && strcmp(list, "all")) {
                    snprintf(names, sizeof names, "%s", list);
                    for (char *t = strtok(names, ", "); t && nw < 64; t = strtok(NULL, ", ")) want[nw++] = t;
                } else for (int p = 0; p < np && p < 64; p++) want[nw++] = pr[p];
                for (int w = 0; w < nw; w++) {
                    if (!is_printer(want[w], pr, np)) {
                        APPEND("UX:lpstat: ERROR: \"%s\" is not a request id or a printer.\n", want[w]);
                        *status = 1;
                        continue;
                    }
                    if (k == 'v' || k == 's' || k == 't') APPEND("device for %s: /dev/null\n", want[w]);
                    if (k == 'a' || k == 't') APPEND("%s accepting requests since %s\n", want[w], date);
                    if (k == 'p' || k == 't') APPEND("printer %s idle.  enabled since %s. available.\n", want[w], date);
                }
            }
            if (list) break;
        }
    }
    return (int)(o < n ? o : n - 1);
}

int applet_cancel(int argc, char **argv, const char *const *pr, int np, int *status, char *out, size_t n)
{
    size_t o = 0;
    out[0] = 0;
    *status = 0;
    if (argc < 2) {
        APPEND("UX:cancel: ERROR: Incorrect usage.\n\tusage: cancel [request-ids] [printers]\n");
        *status = 1;
    }
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-') continue;
        if (is_printer(argv[i], pr, np)) APPEND("UX:cancel: WARNING: No request is printing on %s.\n", argv[i]);
        else {
            APPEND("UX:cancel: WARNING: Request \"%s\" doesn't exist.\n", argv[i]);
            *status = 1;
        }
    }
    return (int)(o < n ? o : n - 1);
}
#undef APPEND

/* ------------------------------------------------------------------ ps */
int applet_ps_header(int full, char *out, size_t n)
{
    return snprintf(out, n, full ? "     UID   PID  PPID  C    STIME TTY      TIME CMD\n" : "   PID TTY      TIME CMD\n");
}

int applet_ps_line(int full, const struct applet_proc *p, long now, char *out, size_t n)
{
    char tm[32], st[32];
    snprintf(tm, sizeof tm, "%ld:%02ld", p->cpu_s / 60, p->cpu_s % 60);
    if (!full) return snprintf(out, n, "%6ld %-8s %4s %s\n", p->pid, p->tty, tm, p->comm);
    time_t t = (time_t)p->start;
    struct tm lt;
    localtime_r(&t, &lt);
    /* started today: the time; else the month and day */
    if (now - p->start < 24 * 3600) strftime(st, sizeof st, "%H:%M:%S", &lt);
    else strftime(st, sizeof st, "%b %d", &lt);
    return snprintf(out, n, "%8s %5ld %5ld %2d %8s %-8s %4s %s\n", p->user, p->pid, p->ppid, 0, st, p->tty, tm, p->args);
}

/* ------------------------------------------------------------------ banner */
/* a 5x7 font, one string per row, for the characters banner draws; others are blank */
static const struct { char c; const char *r[7]; } font[] = {
    {'A', {" ### ", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"}},
    {'B', {"#### ", "#   #", "#   #", "#### ", "#   #", "#   #", "#### "}},
    {'C', {" ### ", "#   #", "#    ", "#    ", "#    ", "#   #", " ### "}},
    {'D', {"#### ", "#   #", "#   #", "#   #", "#   #", "#   #", "#### "}},
    {'E', {"#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#####"}},
    {'F', {"#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#    "}},
    {'G', {" ### ", "#   #", "#    ", "# ###", "#   #", "#   #", " ####"}},
    {'H', {"#   #", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"}},
    {'I', {" ### ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", " ### "}},
    {'J', {"  ###", "   # ", "   # ", "   # ", "   # ", "#  # ", " ##  "}},
    {'K', {"#   #", "#  # ", "# #  ", "##   ", "# #  ", "#  # ", "#   #"}},
    {'L', {"#    ", "#    ", "#    ", "#    ", "#    ", "#    ", "#####"}},
    {'M', {"#   #", "## ##", "# # #", "# # #", "#   #", "#   #", "#   #"}},
    {'N', {"#   #", "#   #", "##  #", "# # #", "#  ##", "#   #", "#   #"}},
    {'O', {" ### ", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "}},
    {'P', {"#### ", "#   #", "#   #", "#### ", "#    ", "#    ", "#    "}},
    {'Q', {" ### ", "#   #", "#   #", "#   #", "# # #", "#  # ", " ## #"}},
    {'R', {"#### ", "#   #", "#   #", "#### ", "# #  ", "#  # ", "#   #"}},
    {'S', {" ####", "#    ", "#    ", " ### ", "    #", "    #", "#### "}},
    {'T', {"#####", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  "}},
    {'U', {"#   #", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "}},
    {'V', {"#   #", "#   #", "#   #", "#   #", "#   #", " # # ", "  #  "}},
    {'W', {"#   #", "#   #", "#   #", "# # #", "# # #", "# # #", " # # "}},
    {'X', {"#   #", "#   #", " # # ", "  #  ", " # # ", "#   #", "#   #"}},
    {'Y', {"#   #", "#   #", " # # ", "  #  ", "  #  ", "  #  ", "  #  "}},
    {'Z', {"#####", "    #", "   # ", "  #  ", " #   ", "#    ", "#####"}},
    {'0', {" ### ", "#   #", "#  ##", "# # #", "##  #", "#   #", " ### "}},
    {'1', {"  #  ", " ##  ", "  #  ", "  #  ", "  #  ", "  #  ", " ### "}},
    {'2', {" ### ", "#   #", "    #", "   # ", "  #  ", " #   ", "#####"}},
    {'3', {"#####", "   # ", "  #  ", "   # ", "    #", "#   #", " ### "}},
    {'4', {"   # ", "  ## ", " # # ", "#  # ", "#####", "   # ", "   # "}},
    {'5', {"#####", "#    ", "#### ", "    #", "    #", "#   #", " ### "}},
    {'6', {"  ## ", " #   ", "#    ", "#### ", "#   #", "#   #", " ### "}},
    {'7', {"#####", "    #", "   # ", "  #  ", " #   ", " #   ", " #   "}},
    {'8', {" ### ", "#   #", "#   #", " ### ", "#   #", "#   #", " ### "}},
    {'9', {" ### ", "#   #", "#   #", " ####", "    #", "   # ", " ##  "}},
    {'-', {"     ", "     ", "     ", "#####", "     ", "     ", "     "}},
    {'.', {"     ", "     ", "     ", "     ", "     ", " ##  ", " ##  "}},
    {':', {"     ", " ##  ", " ##  ", "     ", " ##  ", " ##  ", "     "}},
    {'!', {"  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "     ", "  #  "}},
};

int applet_banner(const char *text, char *out, size_t n)
{
    size_t o = 0, len = strlen(text);
    if (len > 10) len = 10;     /* (as Solaris: ten characters a line) */
    out[0] = 0;
    for (int row = 0; row < 7; row++) {
        size_t start = o;
        for (size_t i = 0; i < len; i++) {
            int c = text[i] >= 'a' && text[i] <= 'z' ? text[i] - 'a' + 'A' : text[i];
            const char *g = "     ";
            for (unsigned k = 0; k < sizeof font / sizeof *font; k++) if (font[k].c == c) { g = font[k].r[row]; break; }
            if (o < n) o += (size_t)snprintf(out + o, n - o, "%s  ", g);
        }
        while (o > start && o <= n && out[o - 1] == ' ') o--;   /* no trailing blanks */
        if (o < n) out[o] = 0;
        if (o < n) o += (size_t)snprintf(out + o, n - o, "\n");
    }
    if (o < n) o += (size_t)snprintf(out + o, n - o, "\n");
    return (int)(o < n ? o : n - 1);
}

/* ------------------------------------------------------------------ ifconfig */
int applet_ifconfig(const char *iface, char *out, size_t n)
{
    if (strcmp(iface, "le0") && strcmp(iface, "-a")) return -1;
    return snprintf(out, n, "le0: flags=863<UP,BROADCAST,NOTRAILERS,RUNNING,MULTICAST> mtu 1500\n"
                            "\tinet 127.0.0.1 netmask ff000000 broadcast 127.255.255.255\n");
}

/* ------------------------------------------------------------------ sort's obsolete keys */
/* "+m.n" or "-p.q" with flags after: the numbers (n, q 0 when missing) and the flags */
static int obs_pos(const char *a, long *f, long *c, const char **flags)
{
    char *e;
    if (a[1] < '0' || a[1] > '9') return 0;
    *f = strtol(a + 1, &e, 10);
    *c = 0;
    if (*e == '.') {
        if (e[1] < '0' || e[1] > '9') return -1;
        *c = strtol(e + 1, &e, 10);
    }
    for (const char *t = e; *t; t++) if (!strchr("bdfiMnr", *t)) return -1;
    *flags = e;
    return 1;
}

int applet_sort_args(int argc, char **argv, char **out, char (*bufs)[32], int max)
{
    int n = 0, nb = 0;
    for (int i = 0; i < argc; i++) {
        long f, c, f2, c2;
        const char *fl, *fl2;
        int r = argv[i][0] == '+' && i > 0 ? obs_pos(argv[i], &f, &c, &fl) : 0;
        if (r < 0) return -1;
        if (!r || nb + 2 > max) { out[n++] = argv[i]; continue; }
        /* the start: field f+1, character c+1 */
        int l = snprintf(bufs[nb], 32, "%ld.%ld%s", f + 1, c + 1, fl);
        /* the end, if the next argument is one: "-p.q" ends after character q of field p+1
           (q 0: at the end of field p) */
        if (i + 1 < argc && argv[i + 1][0] == '-' && obs_pos(argv[i + 1], &f2, &c2, &fl2) == 1) {
            if (c2 > 0) snprintf(bufs[nb] + l, (size_t)(32 - l), ",%ld.%ld%s", f2 + 1, c2, fl2);
            else snprintf(bufs[nb] + l, (size_t)(32 - l), ",%ld%s", f2, fl2);
            i++;
        }
        out[n++] = "-k";
        out[n++] = bufs[nb++];
    }
    out[n] = NULL;
    return n;
}
