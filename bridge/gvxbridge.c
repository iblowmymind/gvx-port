/*
 * gvxbridge.c - the shell bridge: host programs (the shells and commands that run
 * GlobalView's scripts) see the guest's view of the file system for the guest's own
 * directories.  Temporary: gvsh replaces it (the reorganization plan, phase 5).
 *
 * Loaded with LD_PRELOAD into a host program that a session starts (vfs/exec.h,
 * gvx_exec_run; GVX_HOME and GVX_SESSION name the session, GVX_CWD the guest's working
 * directory).  The libc calls that take a path are interposed: a path below one of the
 * guest's directories (/opt/XSoft, /tmp, /xws, ...: bridged[] below) is a guest path and
 * goes through libgvxvfs; every other path is the host's, untouched.  The working
 * directory is kept as the guest sees it; relative paths are taken from it.  execve of a
 * guest path is the session's exec dispatch (a SPARC program runs as its native
 * translation, a script with its interpreter); a translated program does not get the
 * bridge.
 *
 * libgvxvfs itself calls libc with host paths: those calls (and everything while the
 * bridge is at work, "inside") go straight to the real functions.
 */
/* libc declares the path arguments nonnull, but callers do pass NULL (utimensat with a NULL path
 * is futimens); the checks stay, built with -fno-delete-null-pointer-checks */
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpointer-bool-conversion"
#pragma clang diagnostic ignored "-Wtautological-pointer-compare"
#else
#pragma GCC diagnostic ignored "-Wnonnull-compare"
#endif
#include "vfs.h"
#include "layout.h"
#include "exec.h"
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#ifdef __linux__
#include <sys/sysmacros.h>
#endif
#include <sys/time.h>
#include <utime.h>
#include <time.h>

#ifndef AT_EMPTY_PATH
#define AT_EMPTY_PATH 0x1000
#endif

/* the guest's directories (and files) a host program reaches through the view */
static const char *const bridged[] = {
    "/tmp", "/var/tmp", "/opt/XSoft", "/XSoft", "/xws", "/wfw", "/online", "/nal", "/scsx", "/export/scsx",
    "/XNSfileServers", "/export/XNSfileServers", "/usr/openwin", "/etc/perms", "/etc/xnsfs", "/etc/XNSusers",
    "/etc/lp", "/var/spool/lp", "/kernel/drv", "/etc/passwd", "/etc/group", "/etc/mnttab",
    "/usr/sbin/swap", "/usr/sbin/psrinfo", "/usr/sbin/autopush", NULL,
};

static int active = -1;
/* "inside": the bridge's own calls to the functions it interposes.  A vfork child shares the
 * parent's memory, and one that execs leaves its count behind, so the count belongs to a pid. */
static __thread int inside_n;
static __thread pid_t inside_pid;
static inline int inside_now(void) { return inside_n && inside_pid == getpid(); }
static inline void enter(void)
{
    pid_t me = getpid();
    if (inside_pid != me) { inside_pid = me; inside_n = 0; }
    inside_n++;
}
static inline void leave(void) { if (inside_n) inside_n--; }
static struct vfs *V;
static struct gvx_layout L;
static char vcwd[VFS_PATH_MAX];

#define REAL(name) static __typeof__(name) *real_##name; if (!real_##name) real_##name = (__typeof__(name) *)dlsym(RTLD_NEXT, #name)

static void init(void)
{
    if (active >= 0) return;
    active = 0;
    enter();
    if (gvx_layout_from_env(&L) == 1 && (V = gvx_layout_vfs(&L, (uint32_t)getuid(), (uint32_t)getgid()))) {
        const char *c = getenv("GVX_CWD");
        char hc[VFS_PATH_MAX];
        if (!c || c[0] != '/') c = getcwd(hc, sizeof hc) ? hc : "/";
        if (vfs_set_cwd(V, c) == 0) {
            snprintf(vcwd, sizeof vcwd, "%s", vfs_getcwd(V));
            active = 1;
        }
    }
    leave();
}
__attribute__((constructor)) static void bridge_ctor(void) { init(); }

static int is_bridged(const char *g)
{
    for (int i = 0; bridged[i]; i++) {
        size_t l = strlen(bridged[i]);
        if (!strncmp(g, bridged[i], l) && (g[l] == '/' || !g[l])) return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ directory descriptors */
#define MAXFD 4096
static struct { char *g; dev_t dev; ino_t ino; } dfd[MAXFD];
static void dfd_note(int fd, const char *g)
{
    if (fd < 0 || fd >= MAXFD) return;
    struct stat st;
    free(dfd[fd].g);
    dfd[fd].g = NULL;
    if (fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) {
        dfd[fd].g = strdup(g);
        dfd[fd].dev = st.st_dev;
        dfd[fd].ino = st.st_ino;
    }
}
static const char *dfd_guest(int fd)
{
    if (fd < 0 || fd >= MAXFD || !dfd[fd].g) return NULL;
    struct stat st;
    if (fstat(fd, &st) < 0 || st.st_dev != dfd[fd].dev || st.st_ino != dfd[fd].ino) { free(dfd[fd].g); dfd[fd].g = NULL; return NULL; }
    return dfd[fd].g;
}

/* Is (dirfd, p) a guest path?  Then g gets the absolute guest path. */
static int guest(int dirfd, const char *p, char *g, size_t n)
{
    if (inside_now() || !p) return 0;
    if (active < 0) init();
    if (active != 1) return 0;
    char t[2 * VFS_PATH_MAX];
    if (p[0] == '/') snprintf(t, sizeof t, "%s", p);
    else {
        const char *base = vcwd;
        if (dirfd != AT_FDCWD) {
            base = dfd_guest(dirfd);
            if (!base) return 0;           /* a host directory */
        }
        snprintf(t, sizeof t, "%s/%s", base, p);
    }
    if (vfs_normalize(t, g, n) < 0) return 0;
    return is_bridged(g);
}

/* ------------------------------------------------------------------ conversions */
static void vstat_to_host(const struct vfs_stat *v, struct stat *st)
{
    memset(st, 0, sizeof *st);
    st->st_mode = v->mode;
    st->st_uid = v->uid;
    st->st_gid = v->gid;
    st->st_nlink = v->nlink ? v->nlink : 1;
    st->st_size = (off_t)v->size;
    st->st_ino = (ino_t)v->ino;
    st->st_dev = (dev_t)v->dev;
    st->st_atim.tv_sec = v->atime;
    st->st_mtim.tv_sec = v->mtime;
    st->st_ctim.tv_sec = v->ctime;
    st->st_blksize = 4096;
    st->st_blocks = (blkcnt_t)((v->size + 511) / 512);
}
static int vstat(const char *g, struct stat *st, int follow)
{
    struct vfs_stat v;
    enter();
    int r = follow ? vfs_stat(V, g, &v) : vfs_lstat(V, g, &v);
    int e = errno;
    if (r == 0) {
        vstat_to_host(&v, st);
        /* a file's device and inode are its host file's, as fstat of a descriptor opened
           on it says (GNU cp compares them) */
        static struct vfs_res res;
        struct stat hs;   /* (inside: stat is the host's) */
        if (S_ISREG(v.mode) && vfs_resolve(V, g, follow ? 0 : VFS_NOFOLLOW, &res) == 0 && res.host[0] &&
            stat(res.host, &hs) == 0 && S_ISREG(hs.st_mode)) {
            st->st_dev = hs.st_dev;
            st->st_ino = hs.st_ino;
        }
    }
    leave();
    errno = e;
    return r;
}
#define IN(expr) ({ enter(); __typeof__(expr) r_ = (expr); int e_ = errno; leave(); errno = e_; r_; })

/* ------------------------------------------------------------------ open */
static int g_open(const char *g, int flags, mode_t mode)
{
    int fd = IN(vfs_open(V, g, flags, mode));
    if (fd >= 0) {
        if (!(flags & O_CLOEXEC)) fcntl(fd, F_SETFD, 0);
        enter();
        dfd_note(fd, g);
        leave();
    }
    return fd;
}
static mode_t va_mode(int flags, va_list ap)
{
    return (flags & O_CREAT) || (flags & O_TMPFILE) == O_TMPFILE ? (mode_t)va_arg(ap, int) : 0;
}
int open(const char *p, int flags, ...)
{
    REAL(open);
    va_list ap; va_start(ap, flags); mode_t m = va_mode(flags, ap); va_end(ap);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) return g_open(g, flags, m);
    return real_open(p, flags, m);
}
int open64(const char *p, int flags, ...)
{
    va_list ap; va_start(ap, flags); mode_t m = va_mode(flags, ap); va_end(ap);
    return open(p, flags, m);
}
int __open_2(const char *p, int flags) { return open(p, flags, 0); }
int __open64_2(const char *p, int flags) { return open(p, flags, 0); }
int openat(int dirfd, const char *p, int flags, ...)
{
    REAL(openat);
    va_list ap; va_start(ap, flags); mode_t m = va_mode(flags, ap); va_end(ap);
    char g[VFS_PATH_MAX];
    if (guest(dirfd, p, g, sizeof g)) return g_open(g, flags, m);
    int fd = real_openat(dirfd, p, flags, m);
    return fd;
}
int openat64(int dirfd, const char *p, int flags, ...)
{
    va_list ap; va_start(ap, flags); mode_t m = va_mode(flags, ap); va_end(ap);
    return openat(dirfd, p, flags, m);
}
int __openat_2(int dirfd, const char *p, int flags) { return openat(dirfd, p, flags, 0); }
int __openat64_2(int dirfd, const char *p, int flags) { return openat(dirfd, p, flags, 0); }
int creat(const char *p, mode_t m) { return open(p, O_WRONLY | O_CREAT | O_TRUNC, m); }
int creat64(const char *p, mode_t m) { return open(p, O_WRONLY | O_CREAT | O_TRUNC, m); }

static int fopen_flags(const char *mode)
{
    int fl = mode[0] == 'r' ? O_RDONLY : mode[0] == 'w' ? O_WRONLY | O_CREAT | O_TRUNC : O_WRONLY | O_CREAT | O_APPEND;
    if (strchr(mode, '+')) fl = (fl & ~O_ACCMODE) | O_RDWR;
    if (strchr(mode, 'e')) fl |= O_CLOEXEC;
    if (strchr(mode, 'x')) fl |= O_EXCL;
    return fl;
}
FILE *fopen(const char *p, const char *mode)
{
    REAL(fopen);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) {
        int fd = g_open(g, fopen_flags(mode), 0666);
        if (fd < 0) return NULL;
        FILE *f = fdopen(fd, mode);
        if (!f) { int e = errno; close(fd); errno = e; }
        return f;
    }
    return real_fopen(p, mode);
}
FILE *fopen64(const char *p, const char *mode) { return fopen(p, mode); }
FILE *freopen(const char *p, const char *mode, FILE *f)
{
    REAL(freopen);
    char g[VFS_PATH_MAX];
    if (p && guest(AT_FDCWD, p, g, sizeof g)) {
        int fd = g_open(g, fopen_flags(mode), 0666);
        if (fd < 0) return NULL;
        fflush(f);
        if (dup2(fd, fileno(f)) < 0) { close(fd); return NULL; }
        close(fd);
        clearerr(f);
        return f;
    }
    return real_freopen(p, mode, f);
}
FILE *freopen64(const char *p, const char *mode, FILE *f) { return freopen(p, mode, f); }

int close(int fd)
{
    REAL(close);
    if (fd >= 0 && fd < MAXFD && dfd[fd].g) { free(dfd[fd].g); dfd[fd].g = NULL; }
    return real_close(fd);
}

/* a duplicate of a guest directory's descriptor is that directory too (GNU rm and find
   dup the descriptor they walk with, then unlinkat relative to the copy) */
static void dfd_copy(int from, int to)
{
    if (to < 0 || to >= MAXFD || to == from) return;
    free(dfd[to].g);
    dfd[to].g = NULL;
    if (from >= 0 && from < MAXFD && dfd[from].g) {
        dfd[to].g = strdup(dfd[from].g);
        dfd[to].dev = dfd[from].dev;
        dfd[to].ino = dfd[from].ino;
    }
}
int dup(int fd)
{
    REAL(dup);
    int r = real_dup(fd);
    if (r >= 0) dfd_copy(fd, r);
    return r;
}
int dup2(int fd, int to)
{
    REAL(dup2);
    int r = real_dup2(fd, to);
    if (r >= 0) dfd_copy(fd, r);
    return r;
}
int dup3(int fd, int to, int flags)
{
    REAL(dup3);
    int r = real_dup3(fd, to, flags);
    if (r >= 0) dfd_copy(fd, r);
    return r;
}
static int fcntl_common(int (*real)(int, int, ...), int fd, int cmd, va_list ap)
{
    /* the third argument is an int or a pointer, passed alike */
    void *arg = va_arg(ap, void *);
    int r = real(fd, cmd, arg);
    if (r >= 0 && (cmd == F_DUPFD || cmd == F_DUPFD_CLOEXEC)) dfd_copy(fd, r);
    return r;
}
int fcntl(int fd, int cmd, ...)
{
    REAL(fcntl);
    va_list ap; va_start(ap, cmd);
    int r = fcntl_common(real_fcntl, fd, cmd, ap);
    va_end(ap);
    return r;
}
int fcntl64(int fd, int cmd, ...)
{
    static int (*real_fcntl64)(int, int, ...);
    if (!real_fcntl64) real_fcntl64 = (int (*)(int, int, ...))dlsym(RTLD_NEXT, "fcntl64");
    if (!real_fcntl64) { REAL(fcntl); real_fcntl64 = real_fcntl; }
    va_list ap; va_start(ap, cmd);
    int r = fcntl_common(real_fcntl64, fd, cmd, ap);
    va_end(ap);
    return r;
}

/* ------------------------------------------------------------------ stat */
int stat(const char *p, struct stat *st)
{
    REAL(stat);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) return vstat(g, st, 1);
    return real_stat(p, st);
}
int lstat(const char *p, struct stat *st)
{
    REAL(lstat);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) return vstat(g, st, 0);
    return real_lstat(p, st);
}
int fstatat(int dirfd, const char *p, struct stat *st, int flags)
{
    REAL(fstatat);
    char g[VFS_PATH_MAX];
    if (p && *p && guest(dirfd, p, g, sizeof g)) return vstat(g, st, !(flags & AT_SYMLINK_NOFOLLOW));
    return real_fstatat(dirfd, p, st, flags);
}
int stat64(const char *p, struct stat64 *st) { return stat(p, (struct stat *)st); }
int lstat64(const char *p, struct stat64 *st) { return lstat(p, (struct stat *)st); }
int fstatat64(int dirfd, const char *p, struct stat64 *st, int flags) { return fstatat(dirfd, p, (struct stat *)st, flags); }
/* glibc before 2.33 */
int __xstat(int ver, const char *p, struct stat *st)
{
    REAL(__xstat);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) return vstat(g, st, 1);
    return real___xstat(ver, p, st);
}
int __lxstat(int ver, const char *p, struct stat *st)
{
    REAL(__lxstat);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) return vstat(g, st, 0);
    return real___lxstat(ver, p, st);
}
int __xstat64(int ver, const char *p, struct stat64 *st) { return __xstat(ver, p, (struct stat *)st); }
int __lxstat64(int ver, const char *p, struct stat64 *st) { return __lxstat(ver, p, (struct stat *)st); }
int __fxstatat(int ver, int dirfd, const char *p, struct stat *st, int flags)
{
    REAL(__fxstatat);
    char g[VFS_PATH_MAX];
    if (p && *p && guest(dirfd, p, g, sizeof g)) return vstat(g, st, !(flags & AT_SYMLINK_NOFOLLOW));
    return real___fxstatat(ver, dirfd, p, st, flags);
}
int __fxstatat64(int ver, int dirfd, const char *p, struct stat64 *st, int flags) { return __fxstatat(ver, dirfd, p, (struct stat *)st, flags); }

#ifdef STATX_BASIC_STATS
int statx(int dirfd, const char *p, int flags, unsigned mask, struct statx *sx)
{
    REAL(statx);
    char g[VFS_PATH_MAX];
    if (p && *p && guest(dirfd, p, g, sizeof g)) {
        struct stat st;
        if (vstat(g, &st, !(flags & AT_SYMLINK_NOFOLLOW)) < 0) return -1;
        memset(sx, 0, sizeof *sx);
        sx->stx_mask = STATX_BASIC_STATS;
        sx->stx_mode = (uint16_t)st.st_mode;
        sx->stx_uid = st.st_uid;
        sx->stx_gid = st.st_gid;
        sx->stx_nlink = (uint32_t)st.st_nlink;
        sx->stx_size = (uint64_t)st.st_size;
        sx->stx_ino = st.st_ino;
        sx->stx_dev_major = major(st.st_dev);   /* (GNU cp compares them with fstat's) */
        sx->stx_dev_minor = minor(st.st_dev);
        sx->stx_rdev_major = major(st.st_rdev);
        sx->stx_rdev_minor = minor(st.st_rdev);
        sx->stx_blksize = (uint32_t)st.st_blksize;
        sx->stx_blocks = (uint64_t)st.st_blocks;
        sx->stx_atime.tv_sec = st.st_atim.tv_sec;
        sx->stx_mtime.tv_sec = st.st_mtim.tv_sec;
        sx->stx_ctime.tv_sec = st.st_ctim.tv_sec;
        return 0;
    }
    return real_statx(dirfd, p, flags, mask, sx);
}
#endif

int access(const char *p, int mode)
{
    REAL(access);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) return IN(vfs_access(V, g, mode));
    return real_access(p, mode);
}
int faccessat(int dirfd, const char *p, int mode, int flags)
{
    REAL(faccessat);
    char g[VFS_PATH_MAX];
    if (guest(dirfd, p, g, sizeof g)) return IN(vfs_access(V, g, mode));
    return real_faccessat(dirfd, p, mode, flags);
}
int euidaccess(const char *p, int mode) { return access(p, mode); }
int eaccess(const char *p, int mode) { return access(p, mode); }

/* ------------------------------------------------------------------ changes */
#define G1(name, rtype, call, realcall, ...)                                     \
    rtype name(__VA_ARGS__)                                                       \
    {                                                                             \
        REAL(name);                                                               \
        char g[VFS_PATH_MAX];                                                     \
        if (guest(AT_FDCWD, p, g, sizeof g)) return IN(call);                     \
        return realcall;                                                          \
    }
G1(mkdir, int, vfs_mkdir(V, g, m), real_mkdir(p, m), const char *p, mode_t m)
G1(rmdir, int, vfs_rmdir(V, g), real_rmdir(p), const char *p)
G1(unlink, int, vfs_unlink(V, g), real_unlink(p), const char *p)
G1(chmod, int, vfs_chmod(V, g, m), real_chmod(p, m), const char *p, mode_t m)
G1(chown, int, vfs_chown(V, g, u, gr, 0), real_chown(p, u, gr), const char *p, uid_t u, gid_t gr)
G1(lchown, int, vfs_chown(V, g, u, gr, VFS_NOFOLLOW), real_lchown(p, u, gr), const char *p, uid_t u, gid_t gr)
G1(truncate, int, vfs_truncate(V, g, len), real_truncate(p, len), const char *p, off_t len)
G1(truncate64, int, vfs_truncate(V, g, len), real_truncate64(p, len), const char *p, off64_t len)
G1(mkfifo, int, vfs_mkfifo(V, g, m), real_mkfifo(p, m), const char *p, mode_t m)
G1(readlink, ssize_t, vfs_readlink(V, g, buf, n), real_readlink(p, buf, n), const char *p, char *buf, size_t n)

int mkdirat(int dirfd, const char *p, mode_t m)
{
    REAL(mkdirat);
    char g[VFS_PATH_MAX];
    if (guest(dirfd, p, g, sizeof g)) return IN(vfs_mkdir(V, g, m));
    return real_mkdirat(dirfd, p, m);
}
int unlinkat(int dirfd, const char *p, int flags)
{
    REAL(unlinkat);
    char g[VFS_PATH_MAX];
    if (guest(dirfd, p, g, sizeof g)) return IN((flags & AT_REMOVEDIR) ? vfs_rmdir(V, g) : vfs_unlink(V, g));
    return real_unlinkat(dirfd, p, flags);
}
int fchmodat(int dirfd, const char *p, mode_t m, int flags)
{
    REAL(fchmodat);
    char g[VFS_PATH_MAX];
    if (guest(dirfd, p, g, sizeof g)) return IN(vfs_chmod(V, g, m));
    return real_fchmodat(dirfd, p, m, flags);
}
int fchownat(int dirfd, const char *p, uid_t u, gid_t gr, int flags)
{
    REAL(fchownat);
    char g[VFS_PATH_MAX];
    if (p && *p && guest(dirfd, p, g, sizeof g)) return IN(vfs_chown(V, g, u, gr, (flags & AT_SYMLINK_NOFOLLOW) ? VFS_NOFOLLOW : 0));
    return real_fchownat(dirfd, p, u, gr, flags);
}
ssize_t readlinkat(int dirfd, const char *p, char *buf, size_t n)
{
    REAL(readlinkat);
    char g[VFS_PATH_MAX];
    if (guest(dirfd, p, g, sizeof g)) return IN(vfs_readlink(V, g, buf, n));
    return real_readlinkat(dirfd, p, buf, n);
}
int mkfifoat(int dirfd, const char *p, mode_t m)
{
    REAL(mkfifoat);
    char g[VFS_PATH_MAX];
    if (guest(dirfd, p, g, sizeof g)) return IN(vfs_mkfifo(V, g, m));
    return real_mkfifoat(dirfd, p, m);
}

/* two paths: both the guest's, or both the host's (a move between them: EXDEV, which mv
   and cp answer by copying) */
static int pair(int da, const char *a, int db, const char *b, char *ga, char *gb)
{
    int x = guest(da, a, ga, VFS_PATH_MAX), y = guest(db, b, gb, VFS_PATH_MAX);
    if (x && y) return 1;
    if (x || y) { errno = EXDEV; return -1; }
    return 0;
}
int rename(const char *a, const char *b)
{
    REAL(rename);
    char ga[VFS_PATH_MAX], gb[VFS_PATH_MAX];
    int k = pair(AT_FDCWD, a, AT_FDCWD, b, ga, gb);
    if (k < 0) return -1;
    if (k) return IN(vfs_rename(V, ga, gb));
    return real_rename(a, b);
}
int renameat(int da, const char *a, int db, const char *b)
{
    REAL(renameat);
    char ga[VFS_PATH_MAX], gb[VFS_PATH_MAX];
    int k = pair(da, a, db, b, ga, gb);
    if (k < 0) return -1;
    if (k) return IN(vfs_rename(V, ga, gb));
    return real_renameat(da, a, db, b);
}
int renameat2(int da, const char *a, int db, const char *b, unsigned flags)
{
    REAL(renameat2);
    char ga[VFS_PATH_MAX], gb[VFS_PATH_MAX];
    int k = pair(da, a, db, b, ga, gb);
    if (k < 0) return -1;
    if (k) {
        if (flags & ~1u) { errno = EINVAL; return -1; }
        if (flags & 1u) {   /* RENAME_NOREPLACE */
            struct stat st;
            if (vstat(gb, &st, 0) == 0) { errno = EEXIST; return -1; }
        }
        return IN(vfs_rename(V, ga, gb));
    }
    return real_renameat2(da, a, db, b, flags);
}
int link(const char *a, const char *b)
{
    REAL(link);
    char ga[VFS_PATH_MAX], gb[VFS_PATH_MAX];
    int k = pair(AT_FDCWD, a, AT_FDCWD, b, ga, gb);
    if (k < 0) return -1;
    if (k) return IN(vfs_link(V, ga, gb));
    return real_link(a, b);
}
int linkat(int da, const char *a, int db, const char *b, int flags)
{
    REAL(linkat);
    char ga[VFS_PATH_MAX], gb[VFS_PATH_MAX];
    int k = pair(da, a, db, b, ga, gb);
    if (k < 0) return -1;
    if (k) return IN(vfs_link(V, ga, gb));
    return real_linkat(da, a, db, b, flags);
}
int symlink(const char *t, const char *p)
{
    REAL(symlink);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) return IN(vfs_symlink(V, t, g));
    return real_symlink(t, p);
}
int symlinkat(const char *t, int dirfd, const char *p)
{
    REAL(symlinkat);
    char g[VFS_PATH_MAX];
    if (guest(dirfd, p, g, sizeof g)) return IN(vfs_symlink(V, t, g));
    return real_symlinkat(t, dirfd, p);
}

static int g_utimes(const char *g, const struct timespec ts[2])
{
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    int64_t at = now.tv_sec, mt = now.tv_sec;
    if (ts) {
        struct stat st;
        if ((ts[0].tv_nsec == UTIME_OMIT || ts[1].tv_nsec == UTIME_OMIT) && vstat(g, &st, 1) < 0) return -1;
        at = ts[0].tv_nsec == UTIME_OMIT ? st.st_atim.tv_sec : ts[0].tv_nsec == UTIME_NOW ? now.tv_sec : ts[0].tv_sec;
        mt = ts[1].tv_nsec == UTIME_OMIT ? st.st_mtim.tv_sec : ts[1].tv_nsec == UTIME_NOW ? now.tv_sec : ts[1].tv_sec;
    }
    return IN(vfs_utimes(V, g, at, mt));
}
int utimensat(int dirfd, const char *p, const struct timespec ts[2], int flags)
{
    REAL(utimensat);
    char g[VFS_PATH_MAX];
    if (p && guest(dirfd, p, g, sizeof g)) return g_utimes(g, ts);
    return real_utimensat(dirfd, p, ts, flags);
}
int utime(const char *p, const struct utimbuf *u)
{
    REAL(utime);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) {
        if (!u) return g_utimes(g, NULL);
        struct timespec ts[2] = {{u->actime, 0}, {u->modtime, 0}};
        return g_utimes(g, ts);
    }
    return real_utime(p, u);
}
int utimes(const char *p, const struct timeval tv[2])
{
    REAL(utimes);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) {
        if (!tv) return g_utimes(g, NULL);
        struct timespec ts[2] = {{tv[0].tv_sec, 0}, {tv[1].tv_sec, 0}};
        return g_utimes(g, ts);
    }
    return real_utimes(p, tv);
}

char *realpath(const char *p, char *out)
{
    REAL(realpath);
    char g[VFS_PATH_MAX];
    if (p && guest(AT_FDCWD, p, g, sizeof g)) {
        struct vfs_res *r = malloc(sizeof *r);
        if (!r) { errno = ENOMEM; return NULL; }
        int rc = IN(vfs_resolve(V, g, 0, r));
        if (rc == 0 && !r->exists) { errno = ENOENT; rc = -1; }
        char *res = NULL;
        if (rc == 0) {
            if (out) { snprintf(out, PATH_MAX, "%s", r->guest); res = out; }
            else res = strdup(r->guest);
        }
        free(r);
        return res;
    }
    return real_realpath(p, out);
}
char *__realpath_chk(const char *p, char *out, size_t n) { (void)n; return realpath(p, out); }
char *canonicalize_file_name(const char *p) { return realpath(p, NULL); }

/* ------------------------------------------------------------------ working directory */
int chdir(const char *p)
{
    REAL(chdir);
    if (active < 0) init();
    if (active != 1 || inside_now()) return real_chdir(p);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) {
        if (IN(vfs_chdir(V, g)) < 0) return -1;
        snprintf(vcwd, sizeof vcwd, "%s", vfs_getcwd(V));
        /* the host's own working directory: the directory's host place, if it has one */
        struct vfs_res *r = malloc(sizeof *r);
        if (r && IN(vfs_resolve(V, ".", 0, r)) == 0 && r->host[0] && real_chdir(r->host) == 0) { }
        else if (real_chdir("/") < 0) { /* nothing better */ }
        free(r);
        return 0;
    }
    /* a host directory: the host's working directory, and the guest's is its name */
    if (real_chdir(p) < 0) return -1;
    char t[2 * VFS_PATH_MAX];
    if (p[0] == '/') snprintf(t, sizeof t, "%s", p); else snprintf(t, sizeof t, "%s/%s", vcwd, p);
    if (vfs_normalize(t, vcwd, sizeof vcwd) < 0) { char h[VFS_PATH_MAX]; if (getcwd(h, sizeof h)) snprintf(vcwd, sizeof vcwd, "%s", h); }
    enter();
    vfs_set_cwd(V, vcwd);
    leave();
    return 0;
}
int fchdir(int fd)
{
    REAL(fchdir);
    const char *g = (active == 1 && !inside_now()) ? dfd_guest(fd) : NULL;
    if (g) { char b[VFS_PATH_MAX]; snprintf(b, sizeof b, "%s", g); return chdir(b); }
    int r = real_fchdir(fd);
    if (r == 0 && active == 1 && !inside_now()) {
        char h[VFS_PATH_MAX];
        REAL(getcwd);
        if (real_getcwd(h, sizeof h)) { snprintf(vcwd, sizeof vcwd, "%s", h); enter(); vfs_set_cwd(V, vcwd); leave(); }
    }
    return r;
}
char *getcwd(char *buf, size_t n)
{
    REAL(getcwd);
    if (active < 0) init();
    if (active != 1 || inside_now()) return real_getcwd(buf, n);
    size_t l = strlen(vcwd) + 1;
    if (!buf) {
        if (n && n < l) { errno = ERANGE; return NULL; }
        return strdup(vcwd);
    }
    if (n < l) { errno = ERANGE; return NULL; }
    memcpy(buf, vcwd, l);
    return buf;
}
char *get_current_dir_name(void) { return getcwd(NULL, 0); }
char *__getcwd_chk(char *buf, size_t n, size_t bn) { (void)bn; return getcwd(buf, n); }

/* ------------------------------------------------------------------ directories */
#define BDIR_MAGIC 0x47564244u
struct bdir {
    uint32_t magic;
    struct vfs_dir *d;
    int fd;
    char g[VFS_PATH_MAX];
    struct dirent de;
    struct dirent64 de64;
    struct bdir *next;
};
static struct bdir *bdirs;
static struct bdir *as_bdir(void *p)
{
    for (struct bdir *b = bdirs; b; b = b->next) if ((void *)b == p) return b;
    return NULL;
}
static DIR *g_opendir(const char *g, int fd)
{
    struct bdir *b = calloc(1, sizeof *b);
    if (!b) return NULL;
    b->d = IN(vfs_opendir(V, g));
    if (!b->d) { int e = errno; free(b); errno = e; return NULL; }
    b->magic = BDIR_MAGIC;
    snprintf(b->g, sizeof b->g, "%s", g);
    b->fd = fd >= 0 ? fd : g_open(g, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
    b->next = bdirs;
    bdirs = b;
    return (DIR *)b;
}
DIR *opendir(const char *p)
{
    REAL(opendir);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) return g_opendir(g, -1);
    return real_opendir(p);
}
DIR *fdopendir(int fd)
{
    REAL(fdopendir);
    const char *g = (active == 1 && !inside_now()) ? dfd_guest(fd) : NULL;
    if (g) { char b[VFS_PATH_MAX]; snprintf(b, sizeof b, "%s", g); return g_opendir(b, fd); }
    return real_fdopendir(fd);
}
static int dtype(int t)
{
    switch (t) {
    case VFS_T_DIR: return DT_DIR;
    case VFS_T_FILE: return DT_REG;
    case VFS_T_LINK: return DT_LNK;
    case 's': return DT_SOCK;
    case 'p': return DT_FIFO;
    default: return DT_UNKNOWN;
    }
}
static uint64_t name_ino(const char *dir, const char *name)
{
    uint64_t h = 1469598103934665603ull;
    for (const char *c = dir; *c; c++) h = (h ^ (uint8_t)*c) * 1099511628211ull;
    h = (h ^ '/') * 1099511628211ull;
    for (const char *c = name; *c; c++) h = (h ^ (uint8_t)*c) * 1099511628211ull;
    return (h & 0x7fffffffu) | 2;
}
struct dirent *readdir(DIR *dp)
{
    REAL(readdir);
    struct bdir *b = as_bdir(dp);
    if (!b) return real_readdir(dp);
    const struct vfs_dirent *e = vfs_readdir(b->d);
    if (!e) return NULL;
    memset(&b->de, 0, sizeof b->de);
    b->de.d_ino = name_ino(b->g, e->name);
    b->de.d_off = vfs_telldir(b->d);
    b->de.d_reclen = sizeof b->de;
    b->de.d_type = (unsigned char)dtype(e->type);
    snprintf(b->de.d_name, sizeof b->de.d_name, "%s", e->name);
    return &b->de;
}
struct dirent64 *readdir64(DIR *dp)
{
    REAL(readdir64);
    struct bdir *b = as_bdir(dp);
    if (!b) return real_readdir64(dp);
    struct dirent *d = readdir(dp);
    if (!d) return NULL;
    memset(&b->de64, 0, sizeof b->de64);
    b->de64.d_ino = d->d_ino;
    b->de64.d_off = d->d_off;
    b->de64.d_reclen = sizeof b->de64;
    b->de64.d_type = d->d_type;
    snprintf(b->de64.d_name, sizeof b->de64.d_name, "%s", d->d_name);
    return &b->de64;
}
int closedir(DIR *dp)
{
    REAL(closedir);
    struct bdir *b = as_bdir(dp);
    if (!b) return real_closedir(dp);
    for (struct bdir **q = &bdirs; *q; q = &(*q)->next) if (*q == b) { *q = b->next; break; }
    IN((vfs_closedir(b->d), 0));
    if (b->fd >= 0) close(b->fd);
    free(b);
    return 0;
}
void rewinddir(DIR *dp)
{
    REAL(rewinddir);
    struct bdir *b = as_bdir(dp);
    if (!b) { real_rewinddir(dp); return; }
    vfs_rewinddir(b->d);
}
long telldir(DIR *dp)
{
    REAL(telldir);
    struct bdir *b = as_bdir(dp);
    return b ? vfs_telldir(b->d) : real_telldir(dp);
}
void seekdir(DIR *dp, long pos)
{
    REAL(seekdir);
    struct bdir *b = as_bdir(dp);
    if (!b) { real_seekdir(dp, pos); return; }
    vfs_seekdir(b->d, pos);
}
int dirfd(DIR *dp)
{
    REAL(dirfd);
    struct bdir *b = as_bdir(dp);
    return b ? b->fd : real_dirfd(dp);
}

/* ------------------------------------------------------------------ exec */
extern char **environ;
static void exec_log(const char *m)
{
    char p[VFS_PATH_MAX];
    gvx_layout_path(&L, L.logs, "bridge.log", p, sizeof p);
    REAL(open);
    int fd = real_open(p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    char line[2 * VFS_PATH_MAX + 64];
    int n = snprintf(line, sizeof line, "[%d] %s\n", (int)getpid(), m);
    if (n > 0 && write(fd, line, (size_t)n) < 0) { /* best effort */ }
    close(fd);
}
int execve(const char *p, char *const argv[], char *const envp[])
{
    REAL(execve);
    char g[VFS_PATH_MAX];
    if (guest(AT_FDCWD, p, g, sizeof g)) {
        enter();
        gvx_exec_run(V, &L, g, argv, envp, exec_log);
        int e = errno;
        leave();
        errno = e;
        return -1;
    }
    /* a host program: it keeps the bridge, and learns the guest's working directory */
    if (active == 1 && !inside_now() && envp) {
        int n = 0;
        while (envp[n]) n++;
        char **env = malloc((size_t)(n + 2) * sizeof *env);
        static char cwdkv[VFS_PATH_MAX + 16];
        if (env) {
            int k = 0;
            for (int i = 0; i < n; i++) if (strncmp(envp[i], "GVX_CWD=", 8)) env[k++] = envp[i];
            snprintf(cwdkv, sizeof cwdkv, "GVX_CWD=%s", vcwd);
            env[k++] = cwdkv;
            env[k] = NULL;
            int r = real_execve(p, argv, env);
            int e = errno;
            free(env);
            errno = e;
            return r;
        }
    }
    return real_execve(p, argv, envp);
}
int execv(const char *p, char *const argv[]) { return execve(p, argv, environ); }
static int path_exec(const char *file, char *const argv[], char *const envp[])
{
    if (strchr(file, '/')) return execve(file, argv, envp);
    const char *path = getenv("PATH");
    if (!path) path = "/bin:/usr/bin";
    int saw_eacces = 0;
    for (const char *d = path;;) {
        size_t l = strcspn(d, ":");
        char full[VFS_PATH_MAX];
        snprintf(full, sizeof full, "%.*s/%s", (int)l, l ? d : ".", file);
        struct stat st;
        if (stat(full, &st) == 0 && S_ISREG(st.st_mode)) {
            execve(full, argv, envp);
            if (errno == EACCES) saw_eacces = 1;
            else if (errno != ENOENT && errno != ENOTDIR) return -1;
        }
        if (!d[l]) break;
        d += l + 1;
    }
    errno = saw_eacces ? EACCES : ENOENT;
    return -1;
}
int execvp(const char *f, char *const argv[]) { return path_exec(f, argv, environ); }
int execvpe(const char *f, char *const argv[], char *const envp[]) { return path_exec(f, argv, envp); }

/* execl, execle, execlp: the argument list into a vector */
#define ARGV_FROM_VA(first, ap, argv, n, max) do {                         \
        argv[0] = (char *)(first); n = 1;                                     \
        while (n < (max) - 1 && (argv[n] = va_arg(ap, char *))) n++;          \
        argv[n] = NULL;                                                       \
    } while (0)
int execl(const char *p, const char *a0, ...)
{
    char *argv[1024]; int n; va_list ap;
    va_start(ap, a0); ARGV_FROM_VA(a0, ap, argv, n, 1024); va_end(ap);
    return execve(p, argv, environ);
}
int execle(const char *p, const char *a0, ...)
{
    char *argv[1024]; int n; va_list ap;
    va_start(ap, a0); ARGV_FROM_VA(a0, ap, argv, n, 1024);
    char *const *envp = va_arg(ap, char *const *);
    va_end(ap);
    return execve(p, argv, envp);
}
int execlp(const char *f, const char *a0, ...)
{
    char *argv[1024]; int n; va_list ap;
    va_start(ap, a0); ARGV_FROM_VA(a0, ap, argv, n, 1024); va_end(ap);
    return path_exec(f, argv, environ);
}
