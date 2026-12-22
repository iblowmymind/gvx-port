/*
 * gvxctl - the session supervisor of an install (the reorganization plan, section 6).
 *
 *   gvxctl start [--display HOST:N] [switches...]   run a GlobalView session (startgvx is
 *                                                   the same command)
 *   gvxctl stop [--force]                           end the running session
 *   gvxctl status                                   is a session running, and what
 *   gvxctl fileservice                              58adm, the File Service's administration
 *                                                   (starts the network services if no
 *                                                   session runs)
 *   gvxctl services [SERVER/SERVICE]                setty, the Services Executive
 *   gvxctl sh [-c CMD | ARGS...]                    the guest's shell (gvsh) with the
 *                                                   session's view of the file system
 *   gvxctl config default | check | show            the configuration file's defaults; check
 *                                                   it; the settings in effect
 *   gvxctl version
 *
 * The install directory is the one this program belongs to (<home>/releases/<id>/
 * port-services/bin/gvxctl), or $GVX_HOME.  A session is one gvxctl start: it takes
 * run/session.lock, generates the session's files, starts the services as its children
 * (xnskernel, xnsstart and tihelper, the SDS Genesis file and File Service, x8proxy, the
 * virtual printer), runs startgvx, and when that ends (or on gvxctl stop, SIGINT, SIGTERM,
 * SIGHUP) ends everything the session started: every process in run/pids, the services,
 * the System V semaphores in run/ipc.list; run/ is emptied.
 */
/* (paths are bounded by VFS_PATH_MAX; a truncated one fails where it is used) */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif
#include "gvxctl.h"
#include "accounts.h"
#include "exec.h"
#include "layout.h"
#include "pidreg.h"
#include "vfs.h"
#include "../nethub/probe.h"
#include <dirent.h>
#include <errno.h>
#include <ctype.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ipc.h>
#include <sys/sem.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <sys/sysctl.h>
#endif

extern char **environ;

static struct gvx_layout L;
static struct gvx_cfg C;
static char home[VFS_PATH_MAX], release_id[256], services[VFS_PATH_MAX];
static FILE *logf;

/* ------------------------------------------------------------------ messages */
static void lg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void lg(const char *fmt, ...)
{
    if (!logf) return;
    char t[32];
    time_t now = time(NULL);
    strftime(t, sizeof t, "%Y-%m-%d %H:%M:%S", localtime(&now));
    va_list ap;
    va_start(ap, fmt);
    fprintf(logf, "%s [%d] ", t, (int)getpid());
    vfprintf(logf, fmt, ap);
    fputc('\n', logf);
    fflush(logf);
    va_end(ap);
}
static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
    char b[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    printf("gvxctl: %s\n", b);
    fflush(stdout);
    lg("%s", b);
}
static pid_t supervisor;        /* this process, once it supervises a session */
static void teardown(void);
static void die(const char *fmt, ...) __attribute__((format(printf, 1, 2), noreturn));
static void die(const char *fmt, ...)
{
    char b[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    fprintf(stderr, "gvxctl: %s\n", b);
    lg("error: %s", b);
    /* a failed start: what was started already is stopped again */
    if (supervisor && supervisor == getpid()) teardown();
    exit(1);
}

static const char *P(char *buf, size_t n, const char *base, const char *rel)
{
    return gvx_layout_path(&L, base, rel, buf, n);
}

/* ------------------------------------------------------------------ the install */
static int self_path(char *out, size_t n)
{
#ifdef __APPLE__
    char b[PATH_MAX];
    uint32_t sz = sizeof b;
    if (_NSGetExecutablePath(b, &sz) != 0) return -1;
    return realpath(b, out) && strlen(out) < n ? 0 : -1;
#else
    ssize_t l = readlink("/proc/self/exe", out, n - 1);
    if (l < 0) return -1;
    out[l] = 0;
    return 0;
#endif
}

/* <home>/releases/<id>/port-services/bin/gvxctl, or $GVX_HOME and releases/current.
   0, or -1 with the reason in why. */
static int locate_install(char *why, size_t n)
{
    const char *e = getenv("GVX_HOME");
    char exe[VFS_PATH_MAX];
    if (e && *e) {
        if (!realpath(e, home)) return snprintf(why, n, "GVX_HOME %s: %s", e, strerror(errno)), -1;
        char cur[VFS_PATH_MAX], t[VFS_PATH_MAX];
        snprintf(cur, sizeof cur, "%s/releases/current", home);
        ssize_t l = readlink(cur, t, sizeof t - 1);
        if (l <= 0) return snprintf(why, n, "%s: no current release", cur), -1;
        t[l] = 0;
        char *b = strrchr(t, '/');
        snprintf(release_id, sizeof release_id, "%s", b ? b + 1 : t);
    } else {
        if (self_path(exe, sizeof exe) < 0) return snprintf(why, n, "cannot find this program's path"), -1;
        char *p[5];
        char t[VFS_PATH_MAX];
        snprintf(t, sizeof t, "%s", exe);
        for (int i = 0; i < 5; i++) {
            p[i] = strrchr(t, '/');
            if (!p[i]) return snprintf(why, n, "%s is not inside an install (releases/<id>/port-services/bin)", exe), -1;
            *p[i] = 0;
        }
        /* t = <home>, p[4]+1 = "releases", p[3]+1 = <id>, p[2]+1 = "port-services" */
        if (strcmp(p[4] + 1, "releases") || strcmp(p[2] + 1, "port-services") || strcmp(p[1] + 1, "bin"))
            return snprintf(why, n, "%s is not inside an install (releases/<id>/port-services/bin)", exe), -1;
        snprintf(home, sizeof home, "%s", t);
        snprintf(release_id, sizeof release_id, "%s", p[3] + 1);
    }
    snprintf(services, sizeof services, "%s/releases/%s/port-services", home, release_id);
    return 0;
}

static void find_install(void)
{
    char why[VFS_PATH_MAX + 128];
    if (locate_install(why, sizeof why) < 0) die("%s", why);
}

static void setup_layout(void)
{
    char cfgp[VFS_PATH_MAX], err[512];
    snprintf(cfgp, sizeof cfgp, "%s/config/gvx-port.toml", home);
    if (gvx_cfg_load(&C, cfgp, err, sizeof err) < 0) die("%s", err);
    const char *hh = getenv("HOME");
    if (gvx_layout_init(&L, home, release_id, C.sds, hh) < 0) die("install %s: %s", home, strerror(errno));
    /* [vfs] */
    L.casefold = !strcmp(C.casefold, "on") ? VFS_CASEFOLD_ON : !strcmp(C.casefold, "off") ? VFS_CASEFOLD_OFF : VFS_CASEFOLD_AUTO;
    for (int i = 0; i < C.nhost_paths; i++)
        if (gvx_layout_add_host(&L, C.host_paths[i]) < 0) die("vfs.host_paths: %s: %s", C.host_paths[i], strerror(errno));
    struct stat st;
    if (stat(L.index, &st) < 0) die("%s: %s (is the release complete?)", L.index, strerror(errno));
    if (gvx_layout_mkdirs(&L) < 0) die("%s: cannot make the install's directories: %s", home, strerror(errno));
    char lp[VFS_PATH_MAX];
    logf = fopen(P(lp, sizeof lp, L.logs, "gvxctl.log"), "a");
}

static void session_env(void)
{
    char s[VFS_PATH_MAX + 300];
    setenv("GVX_HOME", home, 1);
    setenv("GVX_SESSION", gvx_layout_session(&L, s, sizeof s), 1);
    /* the guest's credentials are virtual: Solaris root and the accounts of GlobalView */
    setenv("GVX_FAKEROOT", "1", 1);
    char b[VFS_PATH_MAX];
    setenv("TMPDIR", P(b, sizeof b, L.run, "tmp"), 1);
    setenv("GVX_PRINTER_DEV", P(b, sizeof b, L.run, "printer/bpp0"), 1);
    setenv("GVX_PRINT_DROP", P(b, sizeof b, L.run, "printer/jobs"), 1);
    /* [printing], for the virtual printer and UNIX Printing's lp */
    if (strcmp(C.print_action, "auto")) setenv("GVX_PRINT_ACTION", C.print_action, 1);
    else unsetenv("GVX_PRINT_ACTION");
    if (*C.printer) setenv("GVX_PRINTER", C.printer, 1);
    else unsetenv("GVX_PRINTER");
    if (strcmp(C.paper, "auto")) setenv("GVX_PAPER", C.paper, 1);
    else unsetenv("GVX_PAPER");
    if (*C.trace) setenv("GVX_TRACE", C.trace, 0);
    unsetenv("LD_PRELOAD");
    unsetenv("GVX_CWD");
}

/* ------------------------------------------------------------------ run/ */
static int lockfd = -1;

/* the session lock: held by a session's supervisor (and its watchdog) for the session's
   life, and for a moment by gvxctl status, stop and start when they look; without wait a
   lock that stays held for a second means a session */
static int take_lock(int wait)
{
    char p[VFS_PATH_MAX];
    if (lockfd < 0) lockfd = open(P(p, sizeof p, L.run, "session.lock"), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lockfd < 0) die("%s: %s", p, strerror(errno));
    if (wait) return flock(lockfd, LOCK_EX);
    for (int i = 0; i < 10; i++) {
        if (flock(lockfd, LOCK_EX | LOCK_NB) == 0) return 0;
        if (errno != EWOULDBLOCK) return -1;
        usleep(100000);
    }
    errno = EWOULDBLOCK;
    return -1;
}

static void rm_tree(const char *p, int keep_top)
{
    struct stat st;
    if (lstat(p, &st) < 0) return;
    if (S_ISDIR(st.st_mode)) {
        chmod(p, 0700);
        DIR *d = opendir(p);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            char c[VFS_PATH_MAX];
            snprintf(c, sizeof c, "%s/%s", p, e->d_name);
            rm_tree(c, 0);
        }
        if (d) closedir(d);
        if (!keep_top) rmdir(p);
    } else
        unlink(p);
}

/* empty run/ (except the lock) */
static void wipe_run(void)
{
    DIR *d = opendir(L.run);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || !strcmp(e->d_name, "session.lock")) continue;
        char c[VFS_PATH_MAX];
        snprintf(c, sizeof c, "%s/%s", L.run, e->d_name);
        rm_tree(c, 0);
    }
    if (d) closedir(d);
}

static int run_is_stale(void)
{
    DIR *d = opendir(L.run);
    struct dirent *e;
    int stale = 0;
    while (d && (e = readdir(d)))
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && strcmp(e->d_name, "session.lock")) {
            /* the empty directories gvx_layout_mkdirs makes are not a session */
            char c[VFS_PATH_MAX];
            snprintf(c, sizeof c, "%s/%s", L.run, e->d_name);
            DIR *s = opendir(c);
            struct dirent *f;
            int empty = s != NULL;
            while (s && (f = readdir(s))) if (strcmp(f->d_name, ".") && strcmp(f->d_name, "..")) empty = 0;
            if (s) closedir(s);
            if (!empty) stale = 1;
        }
    if (d) closedir(d);
    return stale;
}

/* ------------------------------------------------------------------ services */
#define MAXSVC 16
static struct svc { char name[32]; pid_t pid; int sigterm_ok; } svc[MAXSVC];
static int nsvc;
static char pid_dir[VFS_PATH_MAX];

static void svc_add(const char *name, pid_t pid, int sigterm_ok)
{
    if (nsvc >= MAXSVC) return;
    snprintf(svc[nsvc].name, sizeof svc[nsvc].name, "%s", name);
    svc[nsvc].pid = pid;
    svc[nsvc].sigterm_ok = sigterm_ok;
    nsvc++;
    gvx_pid_register(pid_dir, pid);
}

static void exec_log(const char *m) { lg("%s", m); }

/* a child process: stdin /dev/null, stdout/stderr to a log of logs/, own process group */
static pid_t spawn(const char *logname, const char *guest_cwd, void (*fn)(void *), void *arg)
{
    fflush(NULL);
    pid_t pid = fork();
    if (pid != 0) return pid;
    setpgid(0, 0);
    signal(SIGINT, SIG_DFL); signal(SIGTERM, SIG_DFL); signal(SIGHUP, SIG_DFL); signal(SIGQUIT, SIG_DFL); signal(SIGCHLD, SIG_DFL);
    int nul = open("/dev/null", O_RDONLY);
    if (nul >= 0) { dup2(nul, 0); close(nul); }
    if (logname) {
        char lp[VFS_PATH_MAX];
        int fd = open(P(lp, sizeof lp, L.logs, logname), O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
    }
    if (logf) { fclose(logf); logf = NULL; }
    gvx_pid_register(pid_dir, getpid());
    (void)guest_cwd;
    fn(arg);
    _exit(127);
}

struct gexec { const char *path; char **argv; char **envp; };
static void run_guest(void *a)
{
    struct gexec *g = a;
    struct vfs *v = gvx_layout_vfs(&L, getuid(), getgid());
    const char *cwd = getenv("GVX_CWD");
    if (v && cwd) vfs_set_cwd(v, cwd);
    gvx_exec_run(v, &L, g->path, g->argv, g->envp ? g->envp : environ, exec_log);
    fprintf(stderr, "gvxctl: cannot run %s: %s\n", g->path, strerror(errno));
    _exit(127);
}
static pid_t guest(const char *logname, const char *cwd, const char *path, char **argv, char **envp)
{
    static struct gexec g;
    g.path = path; g.argv = argv; g.envp = envp;
    setenv("GVX_CWD", cwd, 1);
    pid_t p = spawn(logname, cwd, run_guest, &g);
    unsetenv("GVX_CWD");
    return p;
}

struct hexec { const char *path; char **argv; };
static void run_host(void *a)
{
    struct hexec *h = a;
    unsetenv("LD_PRELOAD");
    execvp(h->path, h->argv);
    fprintf(stderr, "gvxctl: cannot run %s: %s\n", h->path, strerror(errno));
    _exit(127);
}
static pid_t host(const char *logname, const char *path, char **argv)
{
    static struct hexec h;
    h.path = path; h.argv = argv;
    return spawn(logname, NULL, run_host, &h);
}

/* wait for a child that is to finish (with a timeout in seconds): its exit status, or -1 */
static int wait_child(pid_t pid, int timeout)
{
    for (int i = 0; i < timeout * 10; i++) {
        int st;
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid) {
            gvx_pid_unregister(pid_dir, pid);
            return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
        }
        if (r < 0) return -1;
        usleep(100000);
    }
    return -1;
}

static int file_exists_host(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

/* ------------------------------------------------------------------ teardown */
static void kill_ipc(void)
{
    char p[VFS_PATH_MAX];
    FILE *f = fopen(P(p, sizeof p, L.run, "ipc.list"), "r");
    if (!f) return;
    char kind[16];
    int id;
    while (fscanf(f, "%15s %d", kind, &id) == 2)
        if (!strcmp(kind, "sem")) semctl(id, 0, IPC_RMID);
    fclose(f);
}

static void reap(void)
{
    while (waitpid(-1, NULL, WNOHANG) > 0) { }
}

static void teardown(void)
{
    lg("ending the session");
    /* the services (their process groups) and every registered process: SIGTERM, five
       seconds, then SIGKILL for what ignores it (xnsstart, the File Service's p10.v5) */
    pid_t groups[MAXSVC];
    int ng = 0;
    for (int i = 0; i < nsvc; i++) if (svc[i].pid > 0) groups[ng++] = svc[i].pid;
    int left = gvx_pid_end_all(pid_dir, groups, ng, 5000, reap);
    if (left) lg("%d processes of the session would not end", left);
    reap();
    kill_ipc();
    wipe_run();
    gvx_layout_mkdirs(&L);
    lg("session cleaned up");
}

/* the watchdog: a process of its own (own session) holding the read end of a pipe whose
   write end only the supervisor has.  End of file means the supervisor is gone; if it went
   without cleaning up (killed), the watchdog ends the session in its place.  It shares the
   session lock, so no new session starts before that is done. */
static int watchdog_fd = -1;
static int write_host(const char *path, const char *text, mode_t mode);
static void start_watchdog(void)
{
    int p[2];
    if (pipe(p) < 0) die("pipe: %s", strerror(errno));
    fflush(NULL);
    pid_t w = fork();
    if (w < 0) die("fork: %s", strerror(errno));
    if (w == 0) {
        close(p[1]);
        setsid();
        signal(SIGINT, SIG_IGN); signal(SIGHUP, SIG_IGN); signal(SIGPIPE, SIG_IGN);
        signal(SIGTERM, SIG_DFL); signal(SIGCHLD, SIG_DFL);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
        char c;
        for (;;) {
            ssize_t r = read(p[0], &c, 1);
            if (r == 0 || (r < 0 && errno != EINTR)) break;
        }
        supervisor = 0;
        if (run_is_stale()) {
            lg("watchdog: the supervisor ended without cleaning up");
            teardown();
        }
        _exit(0);
    }
    close(p[0]);
    fcntl(p[1], F_SETFD, FD_CLOEXEC);
    watchdog_fd = p[1];
    char wp[VFS_PATH_MAX], t[32];
    snprintf(t, sizeof t, "%d\n", (int)w);
    write_host(P(wp, sizeof wp, L.run, "watchdog"), t, 0644);
    lg("watchdog %d", (int)w);
}

/* ------------------------------------------------------------------ generated files */
static int write_host(const char *path, const char *text, mode_t mode)
{
    char d[VFS_PATH_MAX];
    snprintf(d, sizeof d, "%s", path);
    for (char *s = d + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(d, 0755); *s = '/'; }
    char t[VFS_PATH_MAX + 8];
    snprintf(t, sizeof t, "%s.tmp", path);
    FILE *f = fopen(t, "w");
    if (!f) return -1;
    fputs(text, f);
    if (fclose(f) != 0) return -1;
    chmod(t, mode);
    return rename(t, path);
}

/* a guest file's content through the view (n-1 bytes at most); -1 if there is none */
static long read_guest(struct vfs *v, const char *p, char *buf, size_t n)
{
    int fd = vfs_open(v, p, O_RDONLY, 0);
    if (fd < 0) return -1;
    long o = 0;
    ssize_t r;
    while ((size_t)o + 1 < n && (r = read(fd, buf + o, n - 1 - (size_t)o)) > 0) o += r;
    buf[o] = 0;
    close(fd);
    return o;
}
static int write_guest(struct vfs *v, const char *p, const char *text, mode_t mode)
{
    int fd = vfs_open(v, p, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) return -1;
    size_t n = strlen(text);
    int rc = write(fd, text, n) == (ssize_t)n ? 0 : -1;
    close(fd);
    return rc;
}

/* GlobalView's local time zone: an entry "LinuxLocal" of misc/localTimeParameters
   ("name EAST|WEST NORTH|SOUTH hours dststart dstend minutes", DST as days of the year),
   selected in misc/localTimeZone, describing the host's zone */
static void gen_timezone(struct vfs *v)
{
    static char buf[65536];
    if (read_guest(v, "/opt/XSoft/GVX/misc/localTimeParameters", buf, sizeof buf) < 0) return;
    /* [session] timezone: a zone other than the computer's */
    char oldtz[256] = "";
    int hadtz = getenv("TZ") != NULL;
    if (hadtz) snprintf(oldtz, sizeof oldtz, "%s", getenv("TZ"));
    if (strcmp(C.timezone, "auto")) {
        setenv("TZ", C.timezone, 1);
        tzset();
    }
    time_t now = time(NULL);
    struct tm tm = *localtime(&now);
    int year = tm.tm_year, start = 0, end = 0, prev = -1;
    long off = 0;
    int have_std = 0;
    for (int d = 0; d < 366; d++) {
        struct tm t = {.tm_year = year, .tm_mon = 0, .tm_mday = 1 + d, .tm_hour = 12, .tm_isdst = -1};
        time_t x = mktime(&t);
        struct tm lt = *localtime(&x);
        if (lt.tm_year != year) break;
        if (!lt.tm_isdst && !have_std) { off = lt.tm_gmtoff; have_std = 1; }
        if (prev >= 0 && lt.tm_isdst > 0 && prev <= 0) start = lt.tm_yday;
        if (prev > 0 && lt.tm_isdst <= 0) end = lt.tm_yday;
        prev = lt.tm_isdst;
    }
    if (!have_std) off = tm.tm_gmtoff;
    if (strcmp(C.timezone, "auto")) {
        if (hadtz) setenv("TZ", oldtz, 1);
        else unsetenv("TZ");
        tzset();
    }
    int south = start > end && end > 0;
    char entry[128];
    long a = off < 0 ? -off : off;
    snprintf(entry, sizeof entry, "LinuxLocal %s %s %02ld %03d %03d %02ld", off >= 0 ? "EAST" : "WEST",
             south ? "SOUTH" : "NORTH", a / 3600, start, end, a % 3600 / 60);
    static char out[65536 + 256];
    size_t o = 0;
    int put = 0;
    for (char *l = buf; *l;) {
        char *nl = strchr(l, '\n');
        size_t len = nl ? (size_t)(nl - l) : strlen(l);
        if (!strncmp(l, "LinuxHost ", 10) || !strncmp(l, "LinuxLocal ", 11)) { l += len + (nl ? 1 : 0); continue; }
        if (!put && !strncmp(l, "XXXXXXXXXX", 10)) { o += (size_t)snprintf(out + o, sizeof out - o, "%s\n", entry); put = 1; }
        o += (size_t)snprintf(out + o, sizeof out - o, "%.*s\n", (int)len, l);
        l += len + (nl ? 1 : 0);
    }
    if (!put) o += (size_t)snprintf(out + o, sizeof out - o, "%s\n", entry);
    if (write_guest(v, "/opt/XSoft/GVX/misc/localTimeParameters", out, 0664) < 0 ||
        write_guest(v, "/opt/XSoft/GVX/misc/localTimeZone", "LinuxLocal\n", 0664) < 0)
        lg("local time zone: %s", strerror(errno));
}

/* UNIX Printing's printers: /etc/lp/printers/<name>/ and lpsched's status file */
static void gen_printers(void)
{
    char names[2][64];
    int n = 0;
    snprintf(names[n++], 64, "GlobalView_PDF");
    if (*C.printer && strcmp(C.printer, "GlobalView_PDF") && !strchr(C.printer, '/') && C.printer[0] != '.')
        snprintf(names[n++], 64, "%s", C.printer);
    char path[VFS_PATH_MAX], text[512], pst[2 * 96] = "";
    size_t o = 0;
    for (int i = 0; i < n; i++) {
        char rel[200];
        snprintf(rel, sizeof rel, "etc/lp/printers/%s/comment", names[i]);
        snprintf(text, sizeof text, "%s\n", i ? "Host printer" : "PDF through the host print dialog");
        if (i) snprintf(text, sizeof text, "Host printer %s\n", names[i]);
        write_host(P(path, sizeof path, L.gen, rel), text, 0644);
        snprintf(rel, sizeof rel, "etc/lp/printers/%s/configuration", names[i]);
        write_host(P(path, sizeof path, L.gen, rel),
                   "Banner: optional\nContent types: postscript,simple\nPrinter type: PS\nInterface: /usr/lib/lp/model/standard\n", 0644);
        o += (size_t)snprintf(pst + o, sizeof pst - o, "%s\nenabled accepting\n+\n", names[i]);
    }
    write_host(P(path, sizeof path, L.gen, "var/spool/lp/system/pstatus"), pst, 0644);
}

/* the keyboard descriptions for X.Org (evdev) and XQuartz servers (keyboard.c), from the
   IBM PC-101 and Sun Type 5 descriptions of the release */
static void gen_keyboards(struct vfs *v)
{
    static char ibm[65536], sun[65536];
    long ni = read_guest(v, "/opt/XSoft/GVX/system/bwsdata/IBMUS101Keyboard.data", ibm, sizeof ibm);
    long ns = read_guest(v, "/opt/XSoft/GVX/system/bwsdata/SunType5Keyboard.data", sun, sizeof sun);
    if (ni < 0 || ns < 0) { lg("keyboard: no IBMUS101/SunType5 description in the release"); return; }
    static const struct { const char *file; int xquartz; } kb[] = {
        {"LinuxPC101Keyboard.data", 0}, {"XQuartzMacKeyboard.data", 1}};
    for (unsigned i = 0; i < sizeof kb / sizeof *kb; i++) {
        struct gvx_kbd_in in = {ibm, "IBMUS101Keyboard.data", (size_t)ni, sun, "SunType5Keyboard.data", (size_t)ns,
                                kb[i].xquartz};
        char *out, msg[512], rel[128], p[VFS_PATH_MAX];
        size_t n;
        if (gvx_keyboard(&in, &out, &n, msg, sizeof msg) < 0) { lg("keyboard %s: %s", kb[i].file, msg); continue; }
        snprintf(rel, sizeof rel, "opt/XSoft/GVX/system/bwsdata/%s", kb[i].file);
        if (write_host(P(p, sizeof p, L.gen, rel), out, 0644) < 0) lg("%s: %s", p, strerror(errno));
        free(out);
    }
}

static void gen_files(struct vfs *v)
{
    static char b[65536];
    char p[VFS_PATH_MAX];
    const char *hh = getenv("HOME");
    if (gvx_accounts(0, getuid(), getgid(), hh, b, sizeof b) == 0) write_host(P(p, sizeof p, L.gen, "etc/passwd"), b, 0644);
    if (gvx_accounts(1, getuid(), getgid(), hh, b, sizeof b) == 0) write_host(P(p, sizeof p, L.gen, "etc/group"), b, 0644);
    /* the boot switches: U (standalone, no network services) as the configuration says */
    long n = read_guest(v, "/opt/XSoft/GVX/system/bwsdata/DefaultStartupSW.data", b, sizeof b);
    if (n >= 0) {
        char sw[256];
        size_t k = 0;
        for (long i = 0; i < n && k < sizeof sw - 3; i++)
            if (b[i] != '\n' && b[i] != 'U') sw[k++] = b[i];
        if (C.standalone) sw[k++] = 'U';
        sw[k++] = '\n';
        sw[k] = 0;
        write_host(P(p, sizeof p, L.gen, "opt/XSoft/GVX/system/bwsdata/DefaultStartupSW.data"), sw, 0644);
    }
    gen_timezone(v);
    gen_printers();
    gen_keyboards(v);
    /* xnsup: gvxctl starts xnsstart and tihelper itself; for Xerox's scripts that look at
       it, an sh script that states the settings in effect */
    snprintf(b, sizeof b,
             "#!/bin/sh\n"
             "# xnsup (GENERATED DYNAMICALLY, CHANGES HERE WILL BE OVERWRITTEN! See gvx-port.toml)\n"
             "# gvxctl starts the XNS services itself (%s%s); what it runs:\n"
             "#   /opt/XSoft/Comm/bin/xnsstart %s0 -d /dev/le\n"
             "#   /opt/XSoft/Comm/bin/tihelper \"default domain\" \"%s\" \"default organization\" \"%s\" "
             "\"courier server dir0\" /scsx/bs5800/bin \"courier server dir1\" /opt/XSoft/Comm/bin "
             "-f /opt/XSoft/Comm/misc/tihelper.strings\n"
             "echo \"xnsup: the XNS services are %s (domain %s, organization %s)\"\n"
             "exit 0\n",
             C.standalone ? "standalone = true: not started" : "network backend ", C.standalone ? "" : C.backend, C.router ? "-r " : "", C.domain,
             C.organization, C.standalone ? "not started (standalone)" : "started by gvxctl", C.domain, C.organization);
    write_host(P(p, sizeof p, L.gen, "opt/XSoft/Comm/bin/xnsup"), b, 0755);
    /* the mounted file systems, as df and Xerox's installation scripts ask */
    write_host(P(p, sizeof p, L.gen, "etc/mnttab"),
               "/dev/dsk/c0t3d0s0\t/\tufs\trw,intr,largefiles,xattr,onerror=panic,suid,dev=800010\t946684800\n"
               "swap\t/tmp\ttmpfs\txattr,dev=1\t946684800\n", 0644);
}

/* the install timestamps XIST makes (the licence grace period starts at the first start) */
/* a volume of data/ the release has directories in (the desktops' A): they are made
   there once, while it is empty */
static void seed_volume(const char *release_rel, const char *data_rel)
{
    char src[VFS_PATH_MAX], dst[VFS_PATH_MAX], p[VFS_PATH_MAX];
    snprintf(src, sizeof src, "%s/root/%s", L.release, release_rel);
    P(dst, sizeof dst, L.data, data_rel);
    DIR *dd = opendir(dst);
    struct dirent *e;
    int empty = 1;
    while (dd && (e = readdir(dd))) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) empty = 0;
    if (dd) closedir(dd);
    if (!empty) return;
    DIR *sd = opendir(src);
    while (sd && (e = readdir(sd))) {
        struct stat st;
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", src, e->d_name);
        if (stat(p, &st) < 0 || !S_ISDIR(st.st_mode)) continue;
        snprintf(p, sizeof p, "%s/%s", dst, e->d_name);
        if (mkdir(p, 0775) == 0) lg("made %s", p);
    }
    if (sd) closedir(sd);
}

static void first_start(struct vfs *v)
{
    seed_volume("opt/XSoft/GVX/desktops", "desktops");
    seed_volume("opt/XSoft/GVX/system/printing", "printing");
    static const char *const stamps[] = {"/opt/XSoft/GVX/system/timestamp.tmp", "/scsx/bs5800/.FSstamp", NULL};
    for (int i = 0; stamps[i]; i++) {
        struct vfs_stat st;
        if (vfs_stat(v, stamps[i], &st) == 0) continue;
        char dir[VFS_PATH_MAX];
        snprintf(dir, sizeof dir, "%s", stamps[i]);
        *strrchr(dir, '/') = 0;
        if (vfs_stat(v, dir, &st) < 0) continue;   /* (no SDS) */
        char tool[VFS_PATH_MAX], out[64] = "";
        snprintf(tool, sizeof tool, "%s/bin/xist-timestamp", services);
        FILE *f = popen(tool, "r");
        if (f) { if (!fgets(out, sizeof out, f)) out[0] = 0; pclose(f); }
        if (!*out) { lg("%s: no timestamp from %s", stamps[i], tool); continue; }
        if (write_guest(v, stamps[i], out, 0644) < 0) lg("%s: %s", stamps[i], strerror(errno));
        else lg("install timestamp %s = %s", stamps[i], strtok(out, "\n"));
    }
}

static int copy_file_host(const char *src, const char *dst)
{
    int in = open(src, O_RDONLY | O_CLOEXEC);
    if (in < 0) return -1;
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out < 0) { int e = errno; close(in); errno = e; return -1; }
    char b[65536];
    ssize_t r = 0;
    int rc = 0;
    while (rc == 0 && (r = read(in, b, sizeof b)) > 0)
        for (ssize_t o = 0, w; o < r; o += w)
            if ((w = write(out, b + o, (size_t)(r - o))) < 0) { rc = -1; break; }
    if (r < 0) rc = -1;
    /* with the source's time, as cp -p: fixval's verifier of a file takes in its time */
    struct stat ss;
    if (rc == 0 && fstat(in, &ss) == 0) {
        struct timeval tv[2] = {{ss.st_atime, 0}, {ss.st_mtime, 0}};
        if (futimes(out, tv) < 0) rc = -1;
    }
    int e = errno;
    close(in);
    if (close(out) < 0 && rc == 0) { rc = -1; e = errno; }
    if (rc < 0) { unlink(dst); errno = e; }
    return rc;
}

/* ------------------------------------------------------------------ the display */
static char gvx_display[64];
static int display_is_sun8(const char *d)
{
    char cmd[512];
    snprintf(cmd, sizeof cmd, "xdpyinfo -display '%s' 2>/dev/null", d);
    FILE *f = popen(cmd, "r");
    if (!f) return 0;
    char line[512];
    int depth8 = 0, bw = 0, any = 0;
    while (fgets(line, sizeof line, f)) {
        any = 1;
        if (strstr(line, "depth of root window:") && strstr(line, " 8 planes")) depth8 = 1;
        if (strstr(line, "black 1, white 0")) bw = 1;
    }
    pclose(f);
    return any && depth8 && bw;
}
static int display_up(const char *d)
{
    /* the name goes into shell commands here and below: a display name's characters only */
    for (const char *c = d; *c; c++)
        if (!isalnum((unsigned char)*c) && !strchr("._:/-", *c)) return 0;
    char cmd[512];
    snprintf(cmd, sizeof cmd, "xdpyinfo -display '%s' >/dev/null 2>&1", d);
    return system(cmd) == 0;
}
static int has_wm(const char *d)
{
    char cmd[512];
    snprintf(cmd, sizeof cmd, "xprop -display '%s' -root _NET_SUPPORTING_WM_CHECK _MOTIF_WM_INFO 2>/dev/null", d);
    FILE *f = popen(cmd, "r");
    if (!f) return 1;
    char line[512];
    int wm = 0;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, "_NET_SUPPORTING_WM_CHECK(WINDOW)", 32) || !strncmp(line, "_MOTIF_WM_INFO(_MOTIF_WM_INFO) =", 32)) wm = 1;
    pclose(f);
    return wm;
}
/* XQuartz answers before its session (xinitrc) has started quartz-wm: "no window manager"
   means nothing there until that has had its time.  Without the wait, a start that also
   starts XQuartz could put twm in quartz-wm's place. */
static int is_xquartz(const char *d)
{
    char cmd[512], line[256];
    snprintf(cmd, sizeof cmd, "xprop -display '%s' -root _NATIVE_SCREEN_ORIGIN 2>/dev/null", d);
    FILE *f = popen(cmd, "r");
    if (!f) return 0;
    int is = fgets(line, sizeof line, f) && !strncmp(line, "_NATIVE_SCREEN_ORIGIN(", 22);
    pclose(f);
    return is;
}
static int stop_now(void);
static int wait_wm(const char *d)
{
    if (has_wm(d)) return 1;
    if (!is_xquartz(d)) return 0;
    lg("waiting for XQuartz's window manager");
    for (int i = 0; i < 40 && !stop_now(); i++) {   /* 10 s */
        usleep(250000);
        if (has_wm(d)) return 1;
    }
    return 0;
}
static int on_path(const char *prog)
{
    const char *path = getenv("PATH");
    if (!path) return 0;
    char b[VFS_PATH_MAX];
    for (const char *d = path; *d;) {
        size_t l = strcspn(d, ":");
        snprintf(b, sizeof b, "%.*s/%s", (int)l, d, prog);
        if (access(b, X_OK) == 0) return 1;
        d += l + (d[l] == ':');
    }
    return 0;
}

#ifdef __APPLE__
/* macOS: when the display is not up and XQuartz is installed, XQuartz is started (open -g
   -a XQuartz, in the background) and gvxctl waits for it, up to 60 s.  With no DISPLAY,
   the display is the one launchd hands out for XQuartz (launchctl getenv DISPLAY: its
   socket path ending in org.xquartz:0). */
static const char *xquartz_display(const char *dpy)
{
    static char d[512];
    if (dpy && *dpy && display_up(dpy)) return dpy;
    if (access("/Applications/Utilities/XQuartz.app", F_OK) < 0 && access("/Applications/XQuartz.app", F_OK) < 0)
        return dpy;
    say("starting XQuartz");
    pid_t pid = fork();
    if (pid == 0) {
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); }
        execlp("open", "open", "-g", "-a", "XQuartz", (char *)NULL);
        _exit(127);
    }
    int st;
    if (pid < 0 || waitpid(pid, &st, 0) < 0 || !WIFEXITED(st) || WEXITSTATUS(st) != 0) {
        say("XQuartz could not be started (open -a XQuartz)");
        return dpy;
    }
    for (int i = 0; i < 120; i++) {
        const char *try = dpy;
        if (!try || !*try) {
            FILE *f = popen("launchctl getenv DISPLAY 2>/dev/null", "r");
            d[0] = 0;
            if (f) {
                if (!fgets(d, sizeof d, f)) d[0] = 0;
                pclose(f);
            }
            d[strcspn(d, "\n")] = 0;
            try = d;
        }
        if (*try && display_up(try)) {
            say("XQuartz is up: display %s", try);
            setenv("DISPLAY", try, 1);
            return try;
        }
        usleep(500000);
    }
    say("XQuartz did not open a display within 60 s");
    return dpy;
}
#endif

/* The display's name as startgvx gets it.  Xerox's startgvx takes a name without a host
   (":5") for the default display and makes it "unix:0"; "unix:5" it leaves alone (and the
   runtime hands the host's Xlib ":5" again). */
static void guest_display(const char *dpy, char *out, size_t n)
{
    if (dpy[0] == ':') snprintf(out, n, "unix%s", dpy);
    else snprintf(out, n, "%s", dpy);
}

static void start_display(const char *dpy)
{
    if (!display_up(dpy)) die("cannot open the X display %s", dpy);
    /* GlobalView's windows are meant to be managed (see the restack patch in
       translator/sparc2c.c, and focus and moving windows): on any display */
    if (!wait_wm(dpy) && !stop_now()) {
        static const char *const wms[] = {"mwm", "olwm", "twm", NULL};
        for (int i = 0; wms[i]; i++) {
            if (!on_path(wms[i])) continue;
            char *av[8] = {(char *)wms[i], NULL};
            if (!strcmp(wms[i], "mwm")) {
                av[1] = "-xrm"; av[2] = "Mwm*enforceKeyFocus: False"; av[3] = "-xrm"; av[4] = "Mwm*startupKeyFocus: False"; av[5] = NULL;
            }
            setenv("DISPLAY", dpy, 1);
            svc_add(wms[i], host("wm.log", wms[i], av), 1);
            say("no window manager on %s: started %s", dpy, wms[i]);
            usleep(500000);
            break;
        }
    }
    if (!strcmp(C.display_mode, "no") || display_is_sun8(dpy)) {
        guest_display(dpy, gvx_display, sizeof gvx_display);
        return;
    }
    /* x8proxy: an 8-bit PseudoColor screen with Sun's colormap on the real display */
    char x8[VFS_PATH_MAX], outp[VFS_PATH_MAX];
    snprintf(x8, sizeof x8, "%s/bin/x8proxy", services);
    P(outp, sizeof outp, L.run, "x8proxy.out");
    int pfd[2];
    if (pipe(pfd) < 0) die("pipe: %s", strerror(errno));
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        dup2(pfd[1], 1);
        close(pfd[0]); close(pfd[1]);
        char lp[VFS_PATH_MAX];
        int fd = open(P(lp, sizeof lp, L.logs, "x8proxy.log"), O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) { dup2(fd, 2); close(fd); }
        int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0) { dup2(nul, 0); close(nul); }
        if (*C.geometry) execl(x8, "x8proxy", "-display", dpy, "-idle", "0", "-geometry", C.geometry, (char *)NULL);
        else execl(x8, "x8proxy", "-display", dpy, "-idle", "0", (char *)NULL);   /* (gvxctl ends it) */
        _exit(127);
    }
    close(pfd[1]);
    svc_add("x8proxy", pid, 1);
    char line[64] = "";
    size_t o = 0;
    for (int i = 0; i < 100 && o < sizeof line - 1; i++) {
        struct timeval tv = {0, 100000};
        fd_set fs;
        FD_ZERO(&fs);
        FD_SET(pfd[0], &fs);
        if (select(pfd[0] + 1, &fs, NULL, NULL, &tv) > 0) {
            ssize_t r = read(pfd[0], line + o, sizeof line - 1 - o);
            if (r <= 0) break;
            o += (size_t)r;
            line[o] = 0;
            if (strchr(line, '\n')) break;
        }
    }
    close(pfd[0]);
    line[strcspn(line, "\r\n")] = 0;
    if (line[0] != ':') die("x8proxy did not start (see logs/x8proxy.log)");
    snprintf(gvx_display, sizeof gvx_display, "unix%s", line);
    say("8-bit display %s (x8proxy) on %s", line, dpy);
}

/* the keyboard description for the X server's keycodes (X.Org evdev, XQuartz) */
static void choose_keyboard(const char *dpy)
{
    if (strcmp(C.keyboard, "auto")) { setenv("XR_KEYBOARD", C.keyboard, 1); return; }
    if (getenv("XR_KEYBOARD")) return;
    char cmd[512];
    snprintf(cmd, sizeof cmd, "PATH=$PATH:/opt/X11/bin xmodmap -display '%s' -pke 2>/dev/null", dpy);
    FILE *f = popen(cmd, "r");
    if (!f) return;
    char line[512];
    const char *kb = NULL;
    while (fgets(line, sizeof line, f)) {
        int kc;
        char ks[64];
        if (sscanf(line, "keycode %d = %63s", &kc, ks) == 2 && !strcmp(ks, "Return")) {
            if (kc == 36) kb = "LinuxPC101Keyboard.data";
            else if (kc == 44) kb = "XQuartzMacKeyboard.data";
        }
    }
    pclose(f);
    if (kb) setenv("XR_KEYBOARD", kb, 1);
}

/* ------------------------------------------------------------------ start */
static volatile sig_atomic_t stop_requested, term_requested, term_needs_control;
static void on_signal(int s)
{
    /* a detached supervisor accepts SIGTERM only together with the control file
       written by gvxctl stop; terminal applications that kill stray descendants
       must not end GlobalView */
    if (s == SIGTERM && term_needs_control) term_requested = 1;
    else stop_requested = s;
}
static int stop_now(void)
{
    if (stop_requested) return 1;
    if (term_requested) {
        term_requested = 0;
        char p[VFS_PATH_MAX];
        struct stat st;
        if (stat(P(p, sizeof p, L.run, "stop-request"), &st) == 0) stop_requested = SIGTERM;
        else lg("ignored SIGTERM without a gvxctl stop request");
    }
    return stop_requested != 0;
}
static void supervisor_signals(void)
{
    term_needs_control = 1;
    struct sigaction sa = {0};
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGINT, SIG_IGN);
    signal(SIGQUIT, SIG_IGN);
    signal(SIGHUP, SIG_IGN);
}

static char *sv(const char *s) { return (char *)s; }

/* the NetHub of this computer ([nethub] server = "on"): started for the session unless
   another install's (or anyone's) hub has the port, which this session then joins as a
   client only; it ends with the session */
static void start_hub(void)
{
    if (strcmp(C.backend, "nethub") || strcmp(C.nethub_server, "on")) return;
    char hub[VFS_PATH_MAX], port[16], rfd[16];
    snprintf(hub, sizeof hub, "%s/bin/nethub", services);
    snprintf(port, sizeof port, "%d", C.nethub_port);
    int p[2];
    if (pipe(p) < 0) { lg("nethub: pipe: %s", strerror(errno)); return; }
    fcntl(p[0], F_SETFD, FD_CLOEXEC);
    snprintf(rfd, sizeof rfd, "%d", p[1]);
    char *av[] = {sv("nethub"), sv("-l"), C.nethub_listen, sv("-p"), port, sv("-r"), rfd, NULL};
    pid_t pid = host("nethub.log", hub, av);
    close(p[1]);
    char line[32] = "";
    struct pollfd pf = {p[0], POLLIN, 0};
    ssize_t r = poll(&pf, 1, 5000) == 1 ? read(p[0], line, sizeof line - 1) : -1;
    close(p[0]);
    if (r > 0) {
        svc_add("nethub", pid, 1);
        say("XNS: NetHub on %s port %d", C.nethub_listen, C.nethub_port);
        return;
    }
    int rc = wait_child(pid, 3);
    if (rc == -1) { kill(pid, SIGTERM); wait_child(pid, 3); }
    if (rc == 3) {
        /* another install's hub, or a program that is not a hub (nethub/probe.h) */
        if (nethub_probe(C.nethub_listen, C.nethub_port, 1000) == 0)
            die("the NetHub port %s:%d is taken by a program that is not a NetHub ([nethub] port in config/gvx-port.toml)",
                C.nethub_listen, C.nethub_port);
        say("XNS: the NetHub port %d is taken (another install's hub): joining it as a client", C.nethub_port);
    } else say("XNS: the NetHub did not start (status %d, see logs/nethub.log); joining %s:%d as a client",
             rc, C.nethub_host, C.nethub_port);
}

static void start_xns(struct vfs *v)
{
    start_hub();
    char sock[VFS_PATH_MAX], xk[VFS_PATH_MAX], lg2[VFS_PATH_MAX];
    P(sock, sizeof sock, L.run, "xnskernel.sock");
    snprintf(xk, sizeof xk, "%s/bin/xnskernel", services);
    setenv("GVX_LOG", P(lg2, sizeof lg2, L.logs, "xnskernel.log"), 1);
    /* the network settings of config/gvx-port.toml as arguments */
    char port[16], maxf[16];
    snprintf(port, sizeof port, "%d", C.nethub_port);
    snprintf(maxf, sizeof maxf, "%d", C.nethub_max_frame);
    char *av[24] = {sv("xnskernel"), sv("-f"), sv("-d"), sv("/kernel/drv"), sv("-a"), sv("/opt/XSoft/Comm/bin/install.ap"),
                    sv("-b"), C.backend, sv("-H"), C.nethub_host, sv("-P"), port, sv("-M"), maxf};
    int ac = 14;
    if (*C.pcap_interface) av[ac++] = sv("-i"), av[ac++] = C.pcap_interface;
    if (strcmp(C.host_id, "auto")) av[ac++] = sv("-x"), av[ac++] = C.host_id;
    av[ac] = NULL;
    svc_add("xnskernel", host("xnskernel.out", xk, av), 1);
    int ok = 0;
    for (int i = 0; i < 200 && !ok; i++) {
        struct stat st;
        if (stat(sock, &st) == 0 && S_ISSOCK(st.st_mode)) ok = 1;
        else if (waitpid(svc[nsvc - 1].pid, NULL, WNOHANG) != 0) break;
        else usleep(100000);
    }
    if (!ok) die("xnskernel did not start (see logs/xnskernel.log)");
    say("XNS: xnskernel ready");
    /* the XNS userland as xnsup starts it on Solaris */
    setenv("GVX_LOG", P(lg2, sizeof lg2, L.logs, "xnsup.log"), 1);
    /* the network number: the one the Clearinghouse's Initialize Network gave the network
       (the Genesis file's NetworkNumber), so that le's address has it from the start */
    static char g[8192], netnum[16];
    netnum[0] = 0;
    if (read_guest(v, "/opt/XSoft/SDS/system/Genesis", g, sizeof g) >= 0) {
        const char *n = strstr(g, "NetworkNumber:");
        if (n) {
            n += 14;
            size_t l = strspn(n, "0123456789abcdefABCDEF");
            if (l > 0 && l <= 8 && (n[l] == 'H' || n[l] == 'h') && strtoul(n, NULL, 16) != 0)
                snprintf(netnum, sizeof netnum, "%.*s", (int)l, n);
        }
    }
    char *xs[12];
    int xa = 0;
    xs[xa++] = sv("xnsstart");
    if (C.router) xs[xa++] = sv("-r");
    xs[xa++] = sv("0"); xs[xa++] = sv("-d"); xs[xa++] = sv("/dev/le");
    if (*netnum) xs[xa++] = sv("-n"), xs[xa++] = netnum;
    xs[xa] = NULL;
    if (*netnum) say("XNS: network number %s (the Genesis file's)", netnum);
    pid_t p = guest("xnsup.log", "/", "/opt/XSoft/Comm/bin/xnsstart", xs, NULL);
    int rc = wait_child(p, 30);
    if (rc != 0) lg("xnsstart: status %d", rc);
    /* (xnsup gives xnsstart ten seconds before tihelper) */
    for (int i = 0; i < 100 && !stop_now(); i++) usleep(100000);
    char *th[] = {sv("tihelper"), sv("default domain"), C.domain, sv("default organization"), C.organization,
                  sv("courier server dir0"), sv("/scsx/bs5800/bin"), sv("courier server dir1"), sv("/opt/XSoft/Comm/bin"),
                  sv("-f"), sv("/opt/XSoft/Comm/misc/tihelper.strings"), NULL};
    svc_add("tihelper", guest("xnsup.log", "/", "/opt/XSoft/Comm/bin/tihelper", th, NULL), 0);
    for (int i = 0; i < 20 && !stop_now(); i++) usleep(100000);
    {   /* tihelper puts itself in the background (its first process exits, with a status
           that means nothing); a signal means it crashed */
        int st;
        pid_t r = waitpid(svc[nsvc - 1].pid, &st, WNOHANG);
        if (r == svc[nsvc - 1].pid) gvx_pid_unregister(pid_dir, r);
        if (r < 0 || (r > 0 && WIFSIGNALED(st)))
            die("tihelper did not start (%s %d; see logs/xnsup.log)", r < 0 ? "error" : "signal", r < 0 ? errno : WTERMSIG(st));
    }
    say("XNS: xnsstart and tihelper started (domain %s, organization %s)", C.domain, C.organization);
    (void)v;
}

static void start_sds(struct vfs *v)
{
    struct vfs_stat st;
    char lg2[VFS_PATH_MAX];
    if (vfs_stat(v, "/opt/XSoft/SDS/bin/init_genesis", &st) == 0) {
        static char g[8192];
        /* a Genesis file written while routing was off has no network number: redo it */
        if (read_guest(v, "/opt/XSoft/SDS/system/Genesis", g, sizeof g) >= 0 && C.router && strstr(g, "\nNetworkNumber:H"))
            vfs_unlink(v, "/opt/XSoft/SDS/system/Genesis");
        if (vfs_stat(v, "/opt/XSoft/SDS/system/Genesis", &st) < 0) {
            setenv("GVX_LOG", P(lg2, sizeof lg2, L.logs, "init_genesis.log"), 1);
            char *av[] = {sv("init_genesis"), NULL};
            int rc = wait_child(guest("init_genesis.log", "/", "/opt/XSoft/SDS/bin/init_genesis", av, NULL), 60);
            say("SDS: Genesis file %s", rc == 0 ? "created" : "not created (see logs/init_genesis.log)");
        }
    }
    /* the XNS File Service: fixval once per release, then 58boot */
    if (vfs_stat(v, "/scsx/bs5800/bin/58boot", &st) < 0 || vfs_stat(v, "/scsx/bs5800/bin/px2.v2", &st) < 0) return;
    char bsd[300], bso[300];
    snprintf(bsd, sizeof bsd, "BS5800_DEF_DOM=%s", C.domain);
    snprintf(bso, sizeof bso, "BS5800_DEF_ORG=%s", C.organization);
    setenv("BS5800_HOME", "/scsx/bs5800", 1);
    setenv("XNS", "/usr/new/xns", 1);
    setenv("NLSPATH", "/scsx/bs5800/adm/cmds/ROOT", 1);
    setenv("BS5800_DEF_DOM", C.domain, 1);
    setenv("BS5800_DEF_ORG", C.organization, 1);
    setenv("GVX_LOG", P(lg2, sizeof lg2, L.logs, "fileservice.log"), 1);
    /* the permission list's ./tmp/init.root: the installer's copy in the SDS variant's /tmp
       (the guest's /tmp is run/tmp, which hides it) */
    char src[VFS_PATH_MAX], dst[VFS_PATH_MAX];
    snprintf(src, sizeof src, "%s/variants/sds/tmp/init.root", L.release);
    P(dst, sizeof dst, L.run, "tmp/init.root");
    char stamp[VFS_PATH_MAX], have[300] = "";
    P(stamp, sizeof stamp, L.data, "port-services/fixval.stamp");
    FILE *f = fopen(stamp, "r");
    if (f) { if (!fgets(have, sizeof have, f)) have[0] = 0; fclose(f); have[strcspn(have, "\n")] = 0; }
    /* until fixval has passed once, the copy is made again when it is not the release's
       file with the release's time (fixval refuses the script then) */
    struct stat s1, s2;
    if (stat(src, &s1) == 0 &&
        (stat(dst, &s2) < 0 || (!have[0] && (s1.st_mtime != s2.st_mtime || s1.st_size != s2.st_size)))) {
        if (copy_file_host(src, dst) < 0) lg("cannot copy %s: %s", src, strerror(errno));
        /* (the release is read-only; the File Service rewrites its copy) */
        chmod(dst, 0644);
    }
    /* fixval stamps the permission list first and the files it names after it: a run that
       stopped in between leaves a list that no later run accepts the release's files
       against, so a list stamped alone is dropped and fixval starts from the release's */
    if (!have[0]) {
        char pl[VFS_PATH_MAX], pr[VFS_PATH_MAX];
        P(pl, sizeof pl, L.data, "sds/scsx/bs5800/adm/perm/bs5800");
        P(pr, sizeof pr, L.data, "sds/scsx/bs5800/adm/perm/ROOT.");
        if (file_exists_host(pl) && !file_exists_host(pr) && unlink(pl) == 0)
            lg("File Service: dropped a permission list that fixval stamped without finishing");
    }
    if (strcmp(have, release_id) && vfs_stat(v, "/scsx/bs5800/etc/fixval", &st) == 0) {
        char *a1[] = {sv("fixval"), sv("/etc/perms/bs5800"), NULL};
        char *a2[] = {sv("fixval"), sv("-l"), sv("/etc/perms/bs5800"), NULL};
        int r1 = wait_child(guest("fileservice.log", "/", "/scsx/bs5800/etc/fixval", a1, NULL), 300);
        int r2 = r1 == 0 ? wait_child(guest("fileservice.log", "/", "/scsx/bs5800/etc/fixval", a2, NULL), 300) : -1;
        if (r1 == 0 && r2 == 0) {
            char t[300];
            snprintf(t, sizeof t, "%s\n", release_id);
            write_host(stamp, t, 0644);
        } else
            say("File Service: fixval failed (%d, %d; see logs/fileservice.log)", r1, r2);
    }
    char *b[] = {sv("58boot"), NULL};
    svc_add("58boot", guest("fileservice.log", "/scsx/bs5800", "/scsx/bs5800/bin/58boot", b, NULL), 0);
    say("XNS: File Service started (log logs/fileservice.log)");
    unsetenv("BS5800_HOME"); unsetenv("XNS"); unsetenv("NLSPATH"); unsetenv("BS5800_DEF_DOM"); unsetenv("BS5800_DEF_ORG");
}

static void start_printer(void)
{
    char dev[VFS_PATH_MAX], tool[VFS_PATH_MAX], jobs[VFS_PATH_MAX], out[VFS_PATH_MAX];
    P(dev, sizeof dev, L.run, "printer/bpp0");
    P(jobs, sizeof jobs, L.run, "printer/jobs");
    P(out, sizeof out, L.data, "port-services/print-jobs");
    mkdir(P(tool, sizeof tool, L.run, "printer"), 0700);
    mkdir(jobs, 0700);
    if (mkfifo(dev, 0600) < 0 && errno != EEXIST) { lg("%s: %s", dev, strerror(errno)); return; }
    snprintf(tool, sizeof tool, "%s/bin/gvxprintd", services);
    if (!file_exists_host(tool)) { lg("%s is missing: no virtual printer", tool); return; }
    char *av[] = {sv("gvxprintd"), sv("serve"), sv("--dev"), dev, sv("--out"), out, NULL};
    svc_add("printd", host("printd.log", tool, av), 1);
}

/* is a process of GlobalView still running: a process of the session that is not one of
   the services (their process groups) nor gvxctl's own group (startgvx's background jobs,
   gvx.initiator and the PCR processes, get process groups of their own) */
static int gvx_running(pid_t init)
{
    (void)init;
    DIR *d = opendir(pid_dir);
    struct dirent *e;
    int n = 0;
    while (d && (e = readdir(d))) {
        char *end;
        long pid = strtol(e->d_name, &end, 10);
        if (*end || pid <= 0 || pid == getpid() || !gvx_pid_alive(pid_dir, (pid_t)pid)) continue;
        pid_t pg = getpgid((pid_t)pid);
        if (pg < 0 || pg == getpgrp()) continue;
        int service = 0;
        for (int k = 0; k < nsvc; k++)
            if (svc[k].pid > 0 && svc[k].pid != init && pg == svc[k].pid) service = 1;
        if (!service) n++;
    }
    if (d) closedir(d);
    return n;
}

/* has a process ended (gone, or a zombie its parent has not collected yet) */
static int proc_ended(pid_t pid)
{
    if (kill(pid, 0) < 0 && errno == ESRCH) return 1;
#ifdef __linux__
    char p[64], b[512];
    snprintf(p, sizeof p, "/proc/%d/stat", (int)pid);
    FILE *f = fopen(p, "r");
    if (!f) return 1;
    size_t n = fread(b, 1, sizeof b - 1, f);
    fclose(f);
    b[n] = 0;
    const char *e = strrchr(b, ')');
    return e && e[1] == ' ' && e[2] == 'Z';
#elif defined(__APPLE__)
    struct kinfo_proc kp;
    size_t len = sizeof kp;
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, (int)pid};
    if (sysctl(mib, 4, &kp, &len, NULL, 0) < 0 || len == 0) return 1;
    return kp.kp_proc.p_stat == SZOMB;
#else
    return 0;
#endif
}

/* GlobalView proper is XWSScript running GVXPackage (the port's XWSScript notes its process
   id in misc/XWSScript.pid).  When it has ended for a few seconds and no new one started,
   GlobalView is over, even if processes of it are left (GVXPackage killed: its other PCR
   processes and gvx.initiator stay) */
static int gvx_main_ended(void)
{
    static int gone_for;
    char p[VFS_PATH_MAX], b[32] = "";
    FILE *f = fopen(P(p, sizeof p, L.run, "misc/XWSScript.pid"), "r");
    if (!f) return 0;
    if (!fgets(b, sizeof b, f)) b[0] = 0;
    fclose(f);
    pid_t pid = (pid_t)atoi(b);
    if (pid <= 0 || !proc_ended(pid)) { gone_for = 0; return 0; }
    return ++gone_for >= 5;
}

/* the environment Xerox's scripts expect */
static void startgvx_env(const char *gvxdpy, const char *hostdpy)
{
    char lp[VFS_PATH_MAX], vps[16];
    setenv("SHELL", "/bin/sh", 1);
    setenv("LANG", "C", 1);
    setenv("OPENWINHOME", "/usr/openwin", 1);
    setenv("PATH", "/opt/XSoft/port/bin:/usr/bin:/bin:/usr/sbin:/usr/openwin/bin:/opt/XSoft/bin", 1);
    if (gvxdpy && *gvxdpy) setenv("DISPLAY", gvxdpy, 1);
    if (hostdpy && *hostdpy) setenv("GVX_HOST_DISPLAY", hostdpy, 1);
    snprintf(vps, sizeof vps, "%d", C.vps);
    setenv("GVX_VPS", vps, 1);
    /* GVX_SHM_EXT_ON is deliberately the user's opt-in: GlobalView's shared-memory
       framebuffer makes complex sheets draw incrementally, slower than the direct
       PutImage path even though small menu updates are cheap. */
    setenv("GVX_LOG", P(lp, sizeof lp, L.logs, "gvxport.log"), 1);
}

/* startgvx's own actions (-status, -quit, -terminate, -version, -help, -reset,
   -fileservice, -services ...): startgvx with those arguments, on the running session's
   display when there is one; -cleanup ends the session (gvxctl stop) */
static int cmd_stop(int argc, char **argv);
static int cmd_fileservice(void);
static int cmd_services(int argc, char **argv);
static int startgvx_action(int argc, char **argv)
{
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "-cleanup")) return cmd_stop(0, NULL);
        if (!strcmp(argv[i], "-fileservice")) return cmd_fileservice();
        if (!strcmp(argv[i], "-services")) return cmd_services(argc - i - 1, argv + i + 1);
    }
    setup_layout();
    P(pid_dir, sizeof pid_dir, L.run, "pids");
    session_env();
    char p[VFS_PATH_MAX], d[256] = "";
    FILE *f = fopen(P(p, sizeof p, L.run, "display"), "r");
    if (f) { if (!fgets(d, sizeof d, f)) d[0] = 0; fclose(f); }
    const char *hostdpy = getenv("DISPLAY");
    char *av[72];
    int k = 0;
    av[k++] = sv("startgvx");
    for (int i = 0; i < argc && k < 70; i++) {
        if ((!strcmp(argv[i], "--display") || !strcmp(argv[i], "-display")) && i + 1 < argc) { hostdpy = argv[++i]; continue; }
        av[k++] = argv[i];
    }
    av[k] = NULL;
    char gd[256] = "";
    if (!*d && hostdpy && *hostdpy) guest_display(hostdpy, gd, sizeof gd);
    startgvx_env(*d ? d : gd, hostdpy);
    const char *cwd = getenv("HOME");
    pid_t pid = guest(NULL, cwd && *cwd ? cwd : "/", "/opt/XSoft/bin/startgvx", av, NULL);
    if (pid < 0) die("cannot run startgvx: %s", strerror(errno));
    int st;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
    gvx_pid_unregister(pid_dir, pid);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

/* put the supervisor in its own session, away from the terminal: the command returns
   while the session it started lives on; its messages stay in logs/gvxctl.log */
static int detach_supervisor(void)
{
    int syncfd[2];
    if (pipe(syncfd) < 0) die("pipe: %s", strerror(errno));
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) die("fork: %s", strerror(errno));
    if (pid > 0) {
        close(syncfd[1]);
        char ok;
        ssize_t r;
        do r = read(syncfd[0], &ok, 1); while (r < 0 && errno == EINTR);
        close(syncfd[0]);
        if (r != 1) die("cannot detach the session supervisor");
        printf("gvxctl: Starting GlobalView…\n");
        fflush(stdout);
        return 1;
    }
    close(syncfd[0]);
    if (setsid() < 0) die("setsid: %s", strerror(errno));
    supervisor_signals();
    int nul = open("/dev/null", O_RDWR);
    if (nul < 0) die("/dev/null: %s", strerror(errno));
    dup2(nul, 0); dup2(nul, 1); dup2(nul, 2);
    if (nul > 2) close(nul);
    if (write(syncfd[1], "x", 1) != 1) _exit(127);
    close(syncfd[1]);
    return 0;
}

static int cmd_start(int argc, char **argv)
{
    if (getuid() == 0) die("GlobalView does not run as root");
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--display") || !strcmp(argv[i], "-display")) { i++; continue; }
        if (argv[i][0] == '-') return startgvx_action(argc, argv);
    }
    setup_layout();
    if (take_lock(0) < 0) {
        if (errno == EWOULDBLOCK) die("a session of %s is running (gvxctl status, gvxctl stop)", home);
        die("%s/session.lock: %s", L.run, strerror(errno));
    }
    if (detach_supervisor()) return 0;
    P(pid_dir, sizeof pid_dir, L.run, "pids");
    if (run_is_stale()) {
        say("the last session did not end cleanly: cleaning up");
        teardown();
    }
    wipe_run();
    if (gvx_layout_mkdirs(&L) < 0) die("%s: %s", L.run, strerror(errno));
    session_env();
    const char *dpy = getenv("DISPLAY");
    int nsw = 0;
    char *sw[64];
    for (int i = 0; i < argc && nsw < 60; i++) {
        if ((!strcmp(argv[i], "--display") || !strcmp(argv[i], "-display")) && i + 1 < argc) { dpy = argv[++i]; continue; }
        sw[nsw++] = argv[i];
    }
    if (!nsw && *C.switches) sw[nsw++] = C.switches;   /* [session] switches */
    if (*C.display) dpy = dpy && *dpy ? dpy : C.display;
#ifdef __APPLE__
    dpy = xquartz_display(dpy);
#endif
    if (!dpy || !*dpy) die("no X display (set DISPLAY or --display)");
    /* what would make the start fail half-way: checked before anything runs */
    if (!display_up(dpy)) die("cannot open the X display %s", dpy);
    if (C.sds) {
        char vs[VFS_PATH_MAX];
        struct stat vst;
        snprintf(vs, sizeof vs, "%s/variants/sds", L.release);
        if (stat(vs, &vst) < 0 || !S_ISDIR(vst.st_mode))
            die("the configuration says sds = true, but release %s has no variants/sds", release_id);
    }
    /* session.json: who supervises */
    char p[VFS_PATH_MAX], t[1024];
    snprintf(t, sizeof t, "{\"supervisor\": %d, \"release\": \"%s\", \"sds\": %s, \"display\": \"%s\"}\n",
             (int)getpid(), release_id, C.sds ? "true" : "false", dpy);
    write_host(P(p, sizeof p, L.run, "session.json"), t, 0644);
    gvx_pid_register(pid_dir, getpid());
    supervisor = getpid();
    start_watchdog();
#ifdef __linux__
    prctl(PR_SET_CHILD_SUBREAPER, 1);
#endif
    lg("starting release %s (%s) on %s", release_id, C.sds ? "sds" : "nosds", dpy);
    struct vfs *v = gvx_layout_vfs(&L, getuid(), getgid());
    if (!v) die("cannot open the view of %s: %s", L.index, strerror(errno));
    first_start(v);
    gen_files(v);
    if (!C.standalone) start_xns(v);
    if (!stop_now() && C.sds && !C.standalone) start_sds(v);
    if (!stop_now()) start_display(dpy);
    if (!stop_now()) start_printer();
    choose_keyboard(dpy);
    pid_t init = -1;
    if (!stop_now()) {
        /* startgvx, with the environment Xerox's scripts expect */
        startgvx_env(gvx_display, dpy);
        write_host(P(p, sizeof p, L.run, "display"), gvx_display, 0644);
        char *av[72];
        int k = 0;
        av[k++] = sv("startgvx");
        for (int i = 0; i < nsw; i++) av[k++] = sw[i];
        av[k] = NULL;
        const char *cwd = getenv("HOME");
        struct vfs_stat st;
        if (!cwd || vfs_stat(v, cwd, &st) < 0) cwd = "/";
        init = guest("startgvx.log", cwd, "/opt/XSoft/bin/startgvx", av, NULL);
        svc_add("startgvx", init, 1);
        say("GlobalView started on %s", gvx_display);
    }
    /* wait for the end: startgvx returns once GlobalView is on its way (or stays, waiting
       for gvx.initiator); the session lasts while a process of GlobalView (not one of the
       services) is alive, and ends when XWSScript, GlobalView proper, has ended */
    int status = 0, init_done = 0;
    while (!stop_now() && init > 0) {
        int st;
        pid_t r;
        while ((r = waitpid(-1, &st, WNOHANG)) > 0) {
            if (r == init) {
                init_done = 1;
                status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
                lg("startgvx ended (%d)", status);
            }
            gvx_pid_unregister(pid_dir, r);
        }
        if (init_done && (status != 0 || !gvx_running(init))) break;
        if (gvx_main_ended()) { lg("XWSScript ended"); break; }
        sleep(1);
    }
    if (init > 0 && !stop_requested) lg("GlobalView ended");
    if (stop_requested) say("stop requested (signal %d)", (int)stop_requested);
    teardown();
    vfs_free(v);
    say("session ended");
    return status;
}

/* ------------------------------------------------------------------ fileservice, services */
/* a guest program in the foreground, on this terminal: its exit status */
static int guest_fg(const char *cwd, const char *path, char **argv)
{
    static struct gexec g;
    g.path = path; g.argv = argv; g.envp = NULL;
    setenv("GVX_CWD", cwd, 1);
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) die("fork: %s", strerror(errno));
    if (pid == 0) {
        signal(SIGINT, SIG_DFL); signal(SIGQUIT, SIG_DFL); signal(SIGTERM, SIG_DFL); signal(SIGHUP, SIG_DFL);
        if (logf) { fclose(logf); logf = NULL; }
        gvx_pid_register(pid_dir, getpid());
        run_guest(&g);
    }
    unsetenv("GVX_CWD");
    /* the terminal's ^C is the program's */
    struct sigaction ign = {0}, oint, oquit;
    ign.sa_handler = SIG_IGN;
    sigaction(SIGINT, &ign, &oint);
    sigaction(SIGQUIT, &ign, &oquit);
    int st = 0, killed = 0;
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR) { st = 0; break; }
        if (stop_requested && !killed) { kill(pid, SIGTERM); killed = 1; }
    }
    sigaction(SIGINT, &oint, NULL);
    sigaction(SIGQUIT, &oquit, NULL);
    gvx_pid_unregister(pid_dir, pid);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

/* the start of a session of gvxctl's own (no GlobalView): lock taken, run/ fresh */
static void begin_session(const char *what)
{
    P(pid_dir, sizeof pid_dir, L.run, "pids");
    if (run_is_stale()) {
        say("the last session did not end cleanly: cleaning up");
        teardown();
    }
    wipe_run();
    if (gvx_layout_mkdirs(&L) < 0) die("%s: %s", L.run, strerror(errno));
    char p[VFS_PATH_MAX], t[1024];
    snprintf(t, sizeof t, "{\"supervisor\": %d, \"release\": \"%s\", \"sds\": %s, \"display\": \"\"}\n",
             (int)getpid(), release_id, C.sds ? "true" : "false");
    write_host(P(p, sizeof p, L.run, "session.json"), t, 0644);
    gvx_pid_register(pid_dir, getpid());
    supervisor = getpid();
    start_watchdog();
#ifdef __linux__
    prctl(PR_SET_CHILD_SUBREAPER, 1);
#endif
    struct sigaction sa = {0};
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    lg("starting release %s (%s): %s", release_id, C.sds ? "sds" : "nosds", what);
}

/* gvxctl fileservice: 58adm, the XNS File Service's administration, as the xnsadm account
   gets it on Solaris.  Without a running session the network services are started for it
   (headless) and stopped again when it ends. */
static int cmd_fileservice(void)
{
    setup_layout();
    P(pid_dir, sizeof pid_dir, L.run, "pids");
    int own = take_lock(0) == 0;
    if (!own && errno != EWOULDBLOCK) die("%s/session.lock: %s", L.run, strerror(errno));
    session_env();
    struct vfs *v = gvx_layout_vfs(&L, getuid(), getgid());
    if (!v) die("cannot open the view of %s: %s", L.index, strerror(errno));
    struct vfs_stat st;
    if (vfs_stat(v, "/scsx/bs5800/bin/58adm", &st) < 0) die("the XNS File Service is not installed (sds = false)");
    if (own) {
        if (C.standalone) die("standalone = true: the File Service needs the network services");
        begin_session("File Service administration");
        first_start(v);
        gen_files(v);
        start_xns(v);
        if (!stop_requested) start_sds(v);
    }
    char lp[VFS_PATH_MAX];
    setenv("HOME", "/scsx/bs5800", 1);
    setenv("USER", "xnsadm", 1);
    setenv("LOGNAME", "xnsadm", 1);
    if (!getenv("TERM")) setenv("TERM", "ansi", 1);
    setenv("RECURS", "YES", 1);
    setenv("BS5800_HOME", "/scsx/bs5800", 1);
    setenv("XNS", "/usr/new/xns", 1);
    setenv("NLSPATH", "/scsx/bs5800/adm/cmds/ROOT", 1);
    setenv("BS5800_DEF_DOM", C.domain, 1);
    setenv("BS5800_DEF_ORG", C.organization, 1);
    setenv("PATH", "/scsx/bs5800/vcs:/scsx/bs5800/bin:/opt/XSoft/port/bin:/usr/bin:/bin:.", 1);
    setenv("GVX_VCRED", "580:580:580:580", 1);   /* xnsadm in GlobalView's accounts */
    setenv("GVX_LOG", P(lp, sizeof lp, L.logs, "fileservice.log"), 1);
    char *av[] = {sv("58adm"), NULL};
    int rc = stop_requested ? 1 : guest_fg("/scsx/bs5800", "/scsx/bs5800/bin/58adm", av);
    unsetenv("GVX_VCRED");
    if (own) {
        teardown();
        say("session ended");
    }
    vfs_free(v);
    return rc;
}

/* gvxctl services [server/service]: setty, the terminal Services Executive of Shared
   Document Services (Clearinghouse, Mail and Print Service); GlobalView has to be running */
static int cmd_services(int argc, char **argv)
{
    setup_layout();
    P(pid_dir, sizeof pid_dir, L.run, "pids");
    if (take_lock(0) == 0) die("no session is running (gvxctl start; the services run in GlobalView)");
    if (errno != EWOULDBLOCK) die("%s/session.lock: %s", L.run, strerror(errno));
    session_env();
    struct vfs *v = gvx_layout_vfs(&L, getuid(), getgid());
    struct vfs_stat st;
    if (!v || vfs_stat(v, "/opt/XSoft/SDS/bin/setty", &st) < 0) die("Shared Document Services are not installed (sds = false)");
    vfs_free(v);
    char lp[VFS_PATH_MAX];
    setenv("GVX_LOG", P(lp, sizeof lp, L.logs, "setty.log"), 1);
    char *av[64];
    int k = 0;
    av[k++] = sv("setty");
    for (int i = 0; i < argc && k < 63; i++) av[k++] = argv[i];
    av[k] = NULL;
    return guest_fg("/", "/opt/XSoft/SDS/bin/setty", av);
}

/* ------------------------------------------------------------------ stop, status */
static int supervisor_pid(void)
{
    char p[VFS_PATH_MAX], b[1024] = "";
    FILE *f = fopen(P(p, sizeof p, L.run, "session.json"), "r");
    if (!f) return -1;
    if (!fgets(b, sizeof b, f)) b[0] = 0;
    fclose(f);
    const char *s = strstr(b, "\"supervisor\":");
    return s ? atoi(s + 13) : -1;
}

static int cmd_stop(int argc, char **argv)
{
    int force = argc > 0 && !strcmp(argv[0], "--force");
    setup_layout();
    P(pid_dir, sizeof pid_dir, L.run, "pids");
    if (take_lock(0) == 0) {
        if (run_is_stale()) { say("cleaning up after a session that did not end cleanly"); teardown(); }
        else say("no session is running");
        return 0;
    }
    int sup = supervisor_pid();
    /* only the process that registered as this session's supervisor is signalled (its
       number may have gone to another process since) */
    if (sup > 0 && !gvx_pid_alive(pid_dir, sup)) sup = -1;
    if (sup > 0 && !force) {
        char sp[VFS_PATH_MAX];
        write_host(P(sp, sizeof sp, L.run, "stop-request"), "stop\n", 0644);
        kill(sup, SIGTERM);
        for (int i = 0; i < 600; i++) {
            if (flock(lockfd, LOCK_EX | LOCK_NB) == 0) { say("session stopped"); return 0; }
            usleep(100000);
        }
        say("the session did not stop within a minute: forcing");
    }
    if (sup > 0) kill(sup, SIGKILL);
    if (take_lock(1) < 0) die("cannot take the session lock: %s", strerror(errno));
    teardown();
    say("session stopped");
    return 0;
}

static int cmd_status(void)
{
    setup_layout();
    P(pid_dir, sizeof pid_dir, L.run, "pids");
    if (take_lock(0) == 0) {
        if (run_is_stale()) {
            say("the last session did not end cleanly: cleaning up");
            teardown();
        }
        printf("no session is running (release %s, %s)\n", release_id, C.sds ? "sds" : "nosds");
        return 3;
    }
    printf("session running: supervisor %d, release %s (%s)\n", supervisor_pid(), release_id, C.sds ? "sds" : "nosds");
    DIR *d = opendir(pid_dir);
    struct dirent *e;
    int n = 0;
    while (d && (e = readdir(d))) if (e->d_name[0] != '.') n++;
    if (d) closedir(d);
    printf("%d registered processes\n", n);
    return 0;
}

/* the guest's shell (or a command through it), in the session's view: /bin/sh is gvsh */
static int cmd_sh(int argc, char **argv)
{
    setup_layout();
    session_env();
    const char *cwd = getenv("GVX_CWD");
    if (!cwd || cwd[0] != '/') setenv("GVX_CWD", "/", 1);
    struct vfs *v = gvx_layout_vfs(&L, getuid(), getgid());
    if (!v) die("cannot open the session's view: %s", strerror(errno));
    if (vfs_set_cwd(v, getenv("GVX_CWD")) < 0) vfs_set_cwd(v, "/");
    char *av[256];
    int k = 0;
    av[k++] = sv("sh");
    for (int i = 0; i < argc && k < 255; i++) av[k++] = argv[i];
    av[k] = NULL;
    gvx_exec_run(v, &L, "/bin/sh", av, environ, NULL);
    die("/bin/sh: %s", strerror(errno));
}

static int usage(void)
{
    fprintf(stderr, "usage: gvxctl start [--display HOST:N] [switches...]\n"
                    "       gvxctl stop [--force]\n"
                    "       gvxctl status\n"
                    "       gvxctl fileservice\n"
                    "       gvxctl services [SERVER/SERVICE]\n"
                    "       gvxctl sh [-c CMD | ARGS...]\n"
                    "       gvxctl config default | check | show\n"
                    "       gvxctl release list | use ID | remove ID\n"
                    "       gvxctl release add PACKAGE.tar.gz|DIR [--prefix DIR] [--sds yes|no] [--standalone yes|no]\n"
                    "                          [--license FILE | --no-license] [--yes] [--force]\n"
                    "       gvxctl backup create [NAME] | list | restore NAME\n"
                    "       gvxctl doctor\n"
                    "       gvxctl license FILE\n"
                    "       gvxctl version\n");
    return 2;
}

int main(int argc, char **argv)
{
    const char *me = strrchr(argv[0], '/');
    me = me ? me + 1 : argv[0];
    if (argc == 3 && !strcmp(argv[1], "config") && !strcmp(argv[2], "default")) { fputs(gvx_cfg_default_text, stdout); return 0; }
    if (argc >= 2 && !strcmp(argv[1], "release")) {
        /* "release add" makes an install where there is none yet */
        if (getuid() == 0) die("GlobalView is not installed or run as root");
        char why[VFS_PATH_MAX + 128];
        int found = locate_install(why, sizeof why) == 0;
        if (!found && !(argc >= 3 && !strcmp(argv[2], "add"))) die("%s", why);
        if (!found && getenv("GVX_HOME") && *getenv("GVX_HOME") && realpath(getenv("GVX_HOME"), home)) found = 1;
        return gvx_cmd_release(argc - 2, argv + 2, found ? home : NULL);
    }
    find_install();
    if (argc >= 2 && (!strcmp(argv[1], "backup") || !strcmp(argv[1], "doctor") || !strcmp(argv[1], "license"))) {
        if (getuid() == 0) die("GlobalView is not installed or run as root");
        if (!strcmp(argv[1], "backup")) return gvx_cmd_backup(argc - 2, argv + 2, home, release_id);
        if (!strcmp(argv[1], "doctor")) return gvx_cmd_doctor(argc - 2, argv + 2, home);
        return gvx_cmd_license(argc - 2, argv + 2, home);
    }
    if (argc == 3 && !strcmp(argv[1], "config") && !strcmp(argv[2], "check")) {
        char cfgp[VFS_PATH_MAX], err[512];
        snprintf(cfgp, sizeof cfgp, "%s/config/gvx-port.toml", home);
        if (gvx_cfg_load(&C, cfgp, err, sizeof err) < 0) { fprintf(stderr, "gvxctl: %s\n", err); return 1; }
        printf("%s: ok\n", cfgp);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "config") && !strcmp(argv[2], "show")) {
        char cfgp[VFS_PATH_MAX], err[512];
        snprintf(cfgp, sizeof cfgp, "%s/config/gvx-port.toml", home);
        if (gvx_cfg_load(&C, cfgp, err, sizeof err) < 0) { fprintf(stderr, "gvxctl: %s\n", err); return 1; }
        printf("# %s, with the defaults of what it does not set\n", cfgp);
        gvx_cfg_print(&C, stdout);
        return 0;
    }
    /* a session and everything around it (stop and status clean up run/, sh and fileservice
       start processes that write into data/) belong to the install's owner */
    if (getuid() == 0 && !(argc >= 2 && !strcmp(argv[1], "version"))) die("GlobalView is not installed or run as root");
    if (!strcmp(me, "startgvx")) return cmd_start(argc - 1, argv + 1);
    if (argc < 2) return usage();
    const char *c = argv[1];
    if (!strcmp(c, "start")) return cmd_start(argc - 2, argv + 2);
    if (!strcmp(c, "stop")) return cmd_stop(argc - 2, argv + 2);
    if (!strcmp(c, "status")) return cmd_status();
    if (!strcmp(c, "sh")) return cmd_sh(argc - 2, argv + 2);
    if (!strcmp(c, "fileservice")) return cmd_fileservice();
    if (!strcmp(c, "services")) return cmd_services(argc - 2, argv + 2);
    if (!strcmp(c, "version")) { printf("gvx-port release %s (install %s)\n", release_id, home); return 0; }
    return usage();
}
