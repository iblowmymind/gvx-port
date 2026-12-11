/* test_applets.c - the output of the Solaris commands the port answers (gvsh/applets.c) */
#include "harness.h"
#include "applets.h"
#include <string.h>

static char out[8192];

TEST(swap)
{
    const char *mi = "MemTotal:       16000000 kB\nMemFree:         1000000 kB\nMemAvailable:    1500000 kB\n"
                     "Cached:          4000000 kB\nSwapTotal:       2000000 kB\nSwapFree:        1000000 kB\n";
    CHECK(applet_swap_linux(mi, 0, out, sizeof out) > 0);
    /* used = (16000000 - 1500000) + (2000000 - 1000000); available capped below 2 GB */
    CHECK_STREQ(out, "total: 11625000k bytes allocated + 3875000k reserved = 15500000k used, 2097151k available\n");
    CHECK(applet_swap_linux(mi, 1, out, sizeof out) > 0);
    CHECK_STREQ(out, "swapfile             dev  swaplo blocks   free\n/dev/swap            0,0      16 4000000 2000000\n");
    /* no MemAvailable (old kernels): free + cached; no swap */
    CHECK(applet_swap_linux("MemTotal: 1000 kB\nMemFree: 100 kB\nCached: 200 kB\n", 0, out, sizeof out) > 0);
    CHECK_STREQ(out, "total: 525k bytes allocated + 175k reserved = 700k used, 300k available\n");
    CHECK_EQ(applet_swap_linux("nothing\n", 0, out, sizeof out), -1);
}

TEST(psrinfo)
{
    applet_psrinfo(2, out, sizeof out);
    CHECK_STREQ(out, "0\ton-line   since 01/01/98 00:00:00\n1\ton-line   since 01/01/98 00:00:00\n");
}

static const char *names(long id, int group)
{
    if (id == 30033) return group ? "gvgroup" : "gv";
    return NULL;
}

TEST(ipcs)
{
    const char *shm =
        "       key      shmid perms                  size  cpid  lpid nattch   uid   gid  cuid  cgid      atime      dtime      ctime                   rss                  swap\n"
        "         0      98313   600               1376796 21007 21007      0 30033 30033 30033 30033 1796981196 1796981285 1796980858                 86016                     0\n"
        "1234567890      65550   777               2123776 15561 15564      0  1000  1000 30033 30033 1796980243 1796980261 1796978883                     0                     0\n";
    const char *sem =
        "       key      semid perms      nsems   uid   gid  cuid  cgid      otime      ctime\n"
        "        -1      32771   600          2 30033 30033 30033 30033 1797003879 1797002949\n";
    applet_ipcs_linux(shm, sem, names, "Fri Dec 11 15:00:00 UTC 2026", out, sizeof out);
    CHECK_STREQ(out, "IPC status from <running system> as of Fri Dec 11 15:00:00 UTC 2026\n"
                     "T         ID      KEY        MODE        OWNER    GROUP\n"
                     "Shared Memory:\n"
                     "m 98313 0x00000000 --rw-rw-rw- gv gvgroup 1376796\n"
                     "m 65550 0x499602d2 --rw-rw-rw- 1000 1000 2123776\n"
                     "Semaphores:\n"
                     "s 32771 0xffffffff --ra-ra-ra- gv gvgroup 2\n");
    /* nothing there */
    applet_ipcs_linux(shm, "", NULL, "now", out, sizeof out);
    CHECK(strstr(out, "Semaphores:\n") && !strstr(out, "\ns "));
}

TEST(uname)
{
    applet_uname("a", "vm", out, sizeof out);
    CHECK_STREQ(out, "SunOS vm 5.6 Generic_105181-05 sun4u sparc SUNW,Ultra-1\n");
    applet_uname("", "vm", out, sizeof out);
    CHECK_STREQ(out, "SunOS\n");
    applet_uname("nrp", "vm", out, sizeof out);
    CHECK_STREQ(out, "vm 5.6 sparc\n");
}

TEST(ps)
{
    /* XWSScript reads "ps -f | cut -c1-20" for the owner and the process number */
    applet_ps_header(1, out, sizeof out);
    CHECK_STREQ(out, "     UID   PID  PPID  C    STIME TTY      TIME CMD\n");
    struct applet_proc p = {4242, 1, "gv", "?", 75, 1000, "gvx", "/opt/XSoft/GVX/bin/gvx -x"};
    applet_ps_line(1, &p, 1000 + 60, out, sizeof out);
    CHECK_EQ(strlen(out) > 20, 1);
    CHECK(!strncmp(out, "      gv  4242     1  0 ", 24));
    CHECK(strstr(out, " ?        1:15 /opt/XSoft/GVX/bin/gvx -x\n") != NULL);
    applet_ps_header(0, out, sizeof out);
    CHECK_STREQ(out, "   PID TTY      TIME CMD\n");
    applet_ps_line(0, &p, 1060, out, sizeof out);
    CHECK_STREQ(out, "  4242 ?        1:15 gvx\n");
}

TEST(banner)
{
    applet_banner("Hi!", out, sizeof out);
    CHECK_STREQ(out, "#   #   ###     #\n"
                     "#   #    #      #\n"
                     "#   #    #      #\n"
                     "#####    #      #\n"
                     "#   #    #      #\n"
                     "#   #    #\n"
                     "#   #   ###     #\n\n");
}

TEST(ifconfig)
{
    CHECK(applet_ifconfig("le0", out, sizeof out) > 0);
    CHECK(!strncmp(out, "le0: flags=863<UP,", 18));
    CHECK_EQ(applet_ifconfig("hme0", out, sizeof out), -1);
}

TEST(sort_keys)
{
    char *o[16], b[8][32];
    char *a1[] = {"sort", "+1.0", NULL};
    CHECK_EQ(applet_sort_args(2, a1, o, b, 8), 3);
    CHECK_STREQ(o[1], "-k"); CHECK_STREQ(o[2], "2.1");
    char *a2[] = {"sort", "-t:", "+2n", "-3", "file", NULL};
    CHECK_EQ(applet_sort_args(5, a2, o, b, 8), 5);
    CHECK_STREQ(o[1], "-t:"); CHECK_STREQ(o[2], "-k"); CHECK_STREQ(o[3], "3.1n,3"); CHECK_STREQ(o[4], "file");
    char *a3[] = {"sort", "+0.2", "-0.5", "-r", NULL};
    CHECK_EQ(applet_sort_args(4, a3, o, b, 8), 4);
    CHECK_STREQ(o[2], "1.3,1.5"); CHECK_STREQ(o[3], "-r");
    char *a4[] = {"sort", "-n", "+x", NULL};
    CHECK_EQ(applet_sort_args(3, a4, o, b, 8), 3);
    CHECK_STREQ(o[2], "+x");        /* (not a key: a file name) */
    char *a5[] = {"sort", "+1.z", NULL};
    CHECK_EQ(applet_sort_args(2, a5, o, b, 8), -1);
}

TEST(lpstat)
{
    const char *pr[] = {"GlobalView_PDF", "office"};
    const char *date = "Mon Dec 07 10:00:00 2026";
    int st;
    char *a1[] = {"lpstat", NULL};
    CHECK_EQ(applet_lpstat(1, a1, pr, 2, date, &st, out, sizeof out), 0);
    CHECK_EQ(st, 0);
    char *a2[] = {"lpstat", "-d", NULL};
    applet_lpstat(2, a2, pr, 2, date, &st, out, sizeof out);
    CHECK_STREQ(out, "system default destination: GlobalView_PDF\n");
    char *a3[] = {"lpstat", "-p", "office", NULL};
    applet_lpstat(3, a3, pr, 2, date, &st, out, sizeof out);
    CHECK_STREQ(out, "printer office idle.  enabled since Mon Dec 07 10:00:00 2026. available.\n");
    char *a4[] = {"lpstat", "-rpGlobalView_PDF,office", "-a", NULL};
    applet_lpstat(3, a4, pr, 2, date, &st, out, sizeof out);
    CHECK_STREQ(out, "scheduler is running\n"
                     "printer GlobalView_PDF idle.  enabled since Mon Dec 07 10:00:00 2026. available.\n"
                     "printer office idle.  enabled since Mon Dec 07 10:00:00 2026. available.\n"
                     "GlobalView_PDF accepting requests since Mon Dec 07 10:00:00 2026\n"
                     "office accepting requests since Mon Dec 07 10:00:00 2026\n");
    CHECK_EQ(st, 0);
    char *a5[] = {"lpstat", "-v", "nosuch", NULL};
    applet_lpstat(3, a5, pr, 2, date, &st, out, sizeof out);
    CHECK_STREQ(out, "UX:lpstat: ERROR: \"nosuch\" is not a request id or a printer.\n");
    CHECK_EQ(st, 1);
    char *a6[] = {"lpstat", "-s", NULL};
    applet_lpstat(2, a6, pr, 1, date, &st, out, sizeof out);
    CHECK_STREQ(out, "scheduler is running\nsystem default destination: GlobalView_PDF\n"
                     "device for GlobalView_PDF: /dev/null\n");
}

TEST(cancel)
{
    const char *pr[] = {"GlobalView_PDF"};
    int st;
    char *a1[] = {"cancel", "GlobalView_PDF", NULL};
    applet_cancel(2, a1, pr, 1, &st, out, sizeof out);
    CHECK_STREQ(out, "UX:cancel: WARNING: No request is printing on GlobalView_PDF.\n");
    CHECK_EQ(st, 0);
    char *a2[] = {"cancel", "GlobalView_PDF-12", NULL};
    applet_cancel(2, a2, pr, 1, &st, out, sizeof out);
    CHECK_STREQ(out, "UX:cancel: WARNING: Request \"GlobalView_PDF-12\" doesn't exist.\n");
    CHECK_EQ(st, 1);
    char *a3[] = {"cancel", NULL};
    applet_cancel(1, a3, pr, 1, &st, out, sizeof out);
    CHECK_EQ(st, 1);
}

int main(void)
{
    RUN(lpstat);
    RUN(cancel);
    RUN(sort_keys);
    RUN(uname);
    RUN(ps);
    RUN(banner);
    RUN(ifconfig);
    RUN(swap);
    RUN(psrinfo);
    RUN(ipcs);
    return harness_done();
}
