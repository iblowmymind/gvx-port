/* pidreg.c - the session's process registry (see pidreg.h) */
#include "pidreg.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

int gvx_pid_start_time(pid_t pid, unsigned long long *t)
{
#ifdef __APPLE__
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, (int)pid};
    struct kinfo_proc kp;
    size_t len = sizeof kp;
    if (sysctl(mib, 4, &kp, &len, NULL, 0) < 0 || len == 0) { errno = ESRCH; return -1; }
    *t = (unsigned long long)kp.kp_proc.p_starttime.tv_sec * 1000000ull + (unsigned long long)kp.kp_proc.p_starttime.tv_usec;
    return 0;
#else
    char p[64], b[1024];
    snprintf(p, sizeof p, "/proc/%d/stat", (int)pid);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) { errno = ESRCH; return -1; }
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0) { errno = ESRCH; return -1; }
    b[n] = 0;
    /* after the command name (which may hold spaces and parentheses): field 3 onwards;
       the start time is field 22 */
    char *q = strrchr(b, ')');
    if (!q) { errno = EINVAL; return -1; }
    q++;
    for (int f = 3; f < 22 && q; f++) { q = strchr(q + 1, ' '); }
    if (!q) { errno = EINVAL; return -1; }
    *t = strtoull(q + 1, NULL, 10);
    /* a zombie is gone as far as the registry is concerned */
    char *st = strrchr(b, ')');
    if (st && st[1] == ' ' && st[2] == 'Z') { errno = ESRCH; return -1; }
    return 0;
#endif
}

int gvx_pid_register(const char *dir, pid_t pid)
{
    unsigned long long t;
    if (gvx_pid_start_time(pid, &t) < 0) return -1;
    char p[4200], tmp[4300], v[32];
    snprintf(p, sizeof p, "%s/%d", dir, (int)pid);
    snprintf(tmp, sizeof tmp, "%s/.%d.new", dir, (int)pid);
    int n = snprintf(v, sizeof v, "%llu\n", t);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    int ok = write(fd, v, (size_t)n) == n;
    close(fd);
    if (!ok || rename(tmp, p) < 0) { unlink(tmp); return -1; }
    return 0;
}

void gvx_pid_unregister(const char *dir, pid_t pid)
{
    char p[4200];
    snprintf(p, sizeof p, "%s/%d", dir, (int)pid);
    unlink(p);
}

static int registered_time(const char *dir, const char *name, unsigned long long *t)
{
    char p[4200], v[32];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, v, sizeof v - 1);
    close(fd);
    if (n <= 0) return -1;
    v[n] = 0;
    *t = strtoull(v, NULL, 10);
    return 0;
}

int gvx_pid_alive(const char *dir, pid_t pid)
{
    char name[32];
    unsigned long long a, b;
    snprintf(name, sizeof name, "%d", (int)pid);
    return registered_time(dir, name, &a) == 0 && gvx_pid_start_time(pid, &b) == 0 && a == b;
}

int gvx_pid_signal_all(const char *dir, int sig)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *de;
    int n = 0;
    pid_t me = getpid();
    while ((de = readdir(d))) {
        char *end;
        long pid = strtol(de->d_name, &end, 10);
        if (*end || pid <= 0) continue;
        unsigned long long a, b;
        if (registered_time(dir, de->d_name, &a) < 0) continue;
        if (gvx_pid_start_time((pid_t)pid, &b) < 0 || a != b) { gvx_pid_unregister(dir, (pid_t)pid); continue; }
        if ((pid_t)pid == me) continue;
        if (kill((pid_t)pid, sig) == 0) n++;
        else if (errno == ESRCH) gvx_pid_unregister(dir, (pid_t)pid);
    }
    closedir(d);
    return n;
}

/* is a process group (or process) still there */
static int group_alive(pid_t g)
{
    return g > 0 && (kill(-g, 0) == 0 || kill(g, 0) == 0);
}

int gvx_pid_end_all(const char *dir, const pid_t *groups, int ngroups, int grace_ms, void (*reap)(void))
{
    for (int i = ngroups - 1; i >= 0; i--)
        if (group_alive(groups[i])) { kill(-groups[i], SIGTERM); kill(groups[i], SIGTERM); }
    gvx_pid_signal_all(dir, SIGTERM);
    int left = 0;
    for (int t = 0; t <= grace_ms; t += 100) {
        if (reap) reap();
        left = gvx_pid_signal_all(dir, 0);
        for (int i = 0; i < ngroups; i++) left += group_alive(groups[i]);
        if (!left) return 0;
        usleep(100000);
    }
    /* what ignores SIGTERM */
    for (int round = 0; round < 50; round++) {
        left = gvx_pid_signal_all(dir, SIGKILL);
        for (int i = 0; i < ngroups; i++)
            if (group_alive(groups[i])) { kill(-groups[i], SIGKILL); kill(groups[i], SIGKILL); left++; }
        if (reap) reap();
        if (!left) return 0;
        usleep(100000);
    }
    if (reap) reap();
    left = gvx_pid_signal_all(dir, 0);
    for (int i = 0; i < ngroups; i++) left += group_alive(groups[i]);
    return left;
}
