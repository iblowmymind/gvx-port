/*
 * pidreg.h - the session's process registry (the reorganization plan, section 6.3).
 *
 * Every process of a session has a file run/pids/<pid> whose content is the process's
 * start time (as the host reports it), written when the process starts (and in the child
 * of a fork) and removed when it exits.  A pid whose start time no longer matches belongs
 * to another, later process: it is not touched.  gvxctl ends a session by killing what the
 * registry names until it is empty.
 */
#ifndef GVX_PIDREG_H
#define GVX_PIDREG_H
#include <sys/types.h>

/* the host's start time of a process (an opaque number: equal for the same process) */
int gvx_pid_start_time(pid_t pid, unsigned long long *t);
/* register / unregister pid in the registry directory (run/pids) */
int gvx_pid_register(const char *dir, pid_t pid);
void gvx_pid_unregister(const char *dir, pid_t pid);
/* is pid registered and still the same process? */
int gvx_pid_alive(const char *dir, pid_t pid);
/* send sig to every registered process that is still the one registered (except the
   caller), drop the entries of processes that are gone; returns how many were signalled */
int gvx_pid_signal_all(const char *dir, int sig);
/* end a session's processes: SIGTERM to the process groups in groups (the services, newest
   last) and to every registered process, up to grace_ms for them to go, then SIGKILL until
   none is left; reap (if given) collects the caller's children meanwhile.  Returns how
   many are still there (0: all gone). */
int gvx_pid_end_all(const char *dir, const pid_t *groups, int ngroups, int grace_ms, void (*reap)(void));
#endif
