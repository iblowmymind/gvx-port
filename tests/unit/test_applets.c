/* test_applets.c - the output of the Solaris commands the port answers (applets/applets.c) */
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

int main(void)
{
    RUN(swap);
    RUN(psrinfo);
    RUN(ipcs);
    return harness_done();
}
