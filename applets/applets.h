/* applets.h - the Solaris commands the guest runs that the port answers itself (swap,
 * psrinfo, autopush, ipcs, lp, lpstat, cancel): one host program, gvxapplets, called by
 * the command's name.  Phase 5 of the reorganization moves them into gvsh.
 *
 * The output formats are functions of their input text, for the unit tests. */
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
#endif
