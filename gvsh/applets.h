/* applets.h - the output formats of the Solaris commands gvsh answers itself (solaris.c):
 * swap, psrinfo, ipcs, uname, ps, banner, ifconfig.  They are functions of their input,
 * for the unit tests (tests/unit/test_applets.c). */
#ifndef GVX_APPLETS_H
#define GVX_APPLETS_H
#include <stddef.h>

/* swap -s / swap -l from the text of /proc/meminfo; Solaris' formats.  The available
   figure stays below 2 GB (GlobalView takes a larger one for none).  Returns the length
   written, or -1 (no figures in the text). */
int applet_swap_linux(const char *meminfo, int list, char *out, size_t n);
/* the same from macOS' figures (KB): physical memory, reclaimable memory, swap total/free */
int applet_swap_figures(long mem_total, long mem_avail, long swap_total, long swap_free, int list, char *out, size_t n);
/* psrinfo: n processors on-line */
int applet_psrinfo(int n, char *out, size_t size);
/* ipcs: Solaris' format ("T ID KEY MODE OWNER GROUP ...", as XWSScript reads it) from the
   text of /proc/sysvipc/shm and /proc/sysvipc/sem; name(uid or gid, is_group) gives the
   owner's names (NULL: numbers) */
int applet_ipcs_linux(const char *shm, const char *sem, const char *(*name)(long id, int group), const char *date,
                      char *out, size_t n);
/* uname: the answers of Solaris 2.6 on an Ultra 1 for the option letters in opts ("a",
   "snrvmpi", "" = "s"); nodename is the host's */
int applet_uname(const char *opts, const char *nodename, char *out, size_t n);

/* ps: Solaris' columns.  full: -f (UID PID PPID C STIME TTY TIME CMD), else PID TTY TIME
   CMD.  The header, then one line per process. */
struct applet_proc {
    long pid, ppid;
    const char *user;           /* owner's name */
    const char *tty;            /* "?" when none */
    long cpu_s;                 /* CPU time, seconds */
    long start;                 /* start time (seconds since the epoch) */
    const char *comm;           /* command name (no -f) */
    const char *args;           /* command line (-f) */
};
int applet_ps_header(int full, char *out, size_t n);
int applet_ps_line(int full, const struct applet_proc *p, long now, char *out, size_t n);

/* banner: each argument in large letters (7 lines of '#'), as Solaris' banner prints */
int applet_banner(const char *text, char *out, size_t n);

/* ifconfig IFACE: the XNS interface le0 is up; any other: -1 (no such interface) */
int applet_ifconfig(const char *iface, char *out, size_t n);
/* lpstat: the LP print service's state as Solaris prints it.  The printers are UNIX
   Printing's destinations (the first is the default); jobs are handed to gvxprintd at once,
   so no request is ever queued.  Options: -r -d -s -t -a -p -v -o -u (a list after -a, -p,
   -v, -o picks printers).  Returns the length written; *status is lpstat's exit status. */
int applet_lpstat(int argc, char **argv, const char *const *printers, int nprinters, const char *date, int *status,
                  char *out, size_t n);
/* cancel ID|PRINTER ...: nothing is queued; the messages go to out, *status as cancel's */
int applet_cancel(int argc, char **argv, const char *const *printers, int nprinters, int *status, char *out, size_t n);
/* sort: Solaris' obsolete key options (+POS1 [-POS2], fields and characters counted from 0)
   as -k options (counted from 1), for a sort that has only those; the other arguments as
   they are.  bufs holds the new options (max entries of 32 bytes).  Returns the new argc
   (out has room for argc + 1 entries), or -1 (a key that is not a number). */
int applet_sort_args(int argc, char **argv, char **out, char (*bufs)[32], int max);
#endif
