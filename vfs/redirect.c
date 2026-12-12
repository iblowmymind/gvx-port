/* redirect.c - the C library's file system calls on the guest's view (see redirect.h) */
#define GVX_REDIRECT_IMPL 1
#include "redirect.h"
#include "vfs.h"
#include "layout.h"
#include "exec.h"
#include "pidreg.h"
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#ifndef __APPLE__
#include <sys/inotify.h>
#endif

#ifndef UTIME_NOW
#define UTIME_NOW ((1l << 30) - 1l)
#define UTIME_OMIT ((1l << 30) - 2l)
#endif
#ifdef __APPLE__
#define ST_ATIME(s) (s)->st_atimespec.tv_sec
#define ST_MTIME(s) (s)->st_mtimespec.tv_sec
#define ST_CTIME(s) (s)->st_ctimespec.tv_sec
#else
#define ST_ATIME(s) (s)->st_atim.tv_sec
#define ST_MTIME(s) (s)->st_mtim.tv_sec
#define ST_CTIME(s) (s)->st_ctim.tv_sec
#endif

extern char **environ;

/* ------------------------------------------------------------------ the session */
static int active = -1;
static struct vfs *V;
static struct gvx_layout L;
static uint32_t vc[4];          /* virtual ruid, euid, rgid, egid */
static char pids[VFS_PATH_MAX];

static void init(void)
{
    if (active >= 0) return;
    active = 0;
    vc[0] = vc[1] = (uint32_t)getuid();
    vc[2] = vc[3] = (uint32_t)getgid();
    const char *c = getenv("GVX_VCRED");
    unsigned a, b, d, e;
    if (c && sscanf(c, "%u:%u:%u:%u", &a, &b, &d, &e) == 4) { vc[0] = a; vc[1] = b; vc[2] = d; vc[3] = e; }
    if (gvx_layout_from_env(&L) != 1) return;
    V = gvx_layout_vfs(&L, (uint32_t)getuid(), (uint32_t)getgid());
    if (!V) return;
    vfs_set_creds(V, vc[1], vc[3]);
    c = getenv("GVX_CWD");
    if (!c || c[0] != '/' || vfs_set_cwd(V, c) < 0) vfs_set_cwd(V, "/");
    gvx_layout_path(&L, L.run, "pids", pids, sizeof pids);
    active = 1;
}
int gvx_r_active(void) { init(); return active == 1; }

/* an absolute guest path for (dirfd, p) into g; 0 when the call is the host's */
static const char *fd_guest(int fd);
static int guest(int dirfd, const char *p, char *g, size_t n)
{
    init();
    if (active != 1 || !p) return 0;
    char t[2 * VFS_PATH_MAX];
    if (p[0] == '/') snprintf(t, sizeof t, "%s", p);
    else {
        const char *base = vfs_getcwd(V);
        if (dirfd != AT_FDCWD) {
            base = fd_guest(dirfd);
            if (!base) return 0;           /* a descriptor the view did not give */
        }
        snprintf(t, sizeof t, "%s/%s", base, p);
    }
    if (vfs_normalize(t, g, n) < 0) { errno = ENAMETOOLONG; return -1; }
    return 1;
}
#define GUEST(d, p, g) do { int k_ = guest(d, p, g, sizeof g); if (k_ < 0) return -1; if (!k_) goto host; } while (0)

/* ------------------------------------------------------------------ descriptors */
#define MAXFD 4096
static struct { char *g; dev_t dev; ino_t ino; } fdt[MAXFD];
static void fd_note(int fd, const char *g)
{
    if (fd < 0 || fd >= MAXFD) return;
    struct stat st;
    free(fdt[fd].g);
    fdt[fd].g = NULL;
    if (fstat(fd, &st) == 0) {
        fdt[fd].g = strdup(g);
        fdt[fd].dev = st.st_dev;
        fdt[fd].ino = st.st_ino;
    }
}
static const char *fd_guest(int fd)
{
    if (fd < 0 || fd >= MAXFD || !fdt[fd].g) return NULL;
    struct stat st;
    if (fstat(fd, &st) < 0 || st.st_dev != fdt[fd].dev || st.st_ino != fdt[fd].ino) {
        free(fdt[fd].g);
        fdt[fd].g = NULL;
        return NULL;
    }
    return fdt[fd].g;
}
static void fd_copy(int from, int to)
{
    if (to < 0 || to >= MAXFD || to == from) return;
    free(fdt[to].g);
    fdt[to].g = NULL;
    if (from >= 0 && from < MAXFD && fdt[from].g) {
        fdt[to].g = strdup(fdt[from].g);
        fdt[to].dev = fdt[from].dev;
        fdt[to].ino = fdt[from].ino;
    }
}

/* ------------------------------------------------------------------ open */
static int g_open(const char *g, int flags, mode_t mode)
{
    int fd = vfs_open(V, g, flags, mode);
    if (fd >= 0) {
        if (!(flags & O_CLOEXEC)) fcntl(fd, F_SETFD, 0);
        fd_note(fd, g);
    }
    return fd;
}
static mode_t va_mode(int flags, va_list ap)
{
#ifdef O_TMPFILE
    if ((flags & O_TMPFILE) == O_TMPFILE) return (mode_t)va_arg(ap, int);
#endif
    return (flags & O_CREAT) ? (mode_t)va_arg(ap, int) : 0;
}
int gvx_r_open(const char *p, int flags, ...)
{
    va_list ap; va_start(ap, flags); mode_t m = va_mode(flags, ap); va_end(ap);
    char g[VFS_PATH_MAX];
    GUEST(AT_FDCWD, p, g);
    return g_open(g, flags, m);
host:
    return open(p, flags, m);
}
int gvx_r_openat(int dirfd, const char *p, int flags, ...)
{
    va_list ap; va_start(ap, flags); mode_t m = va_mode(flags, ap); va_end(ap);
    char g[VFS_PATH_MAX];
    GUEST(dirfd, p, g);
    return g_open(g, flags, m);
host:
    return openat(dirfd, p, flags, m);
}
int gvx_r_creat(const char *p, mode_t m) { return gvx_r_open(p, O_WRONLY | O_CREAT | O_TRUNC, m); }

static int fopen_flags(const char *mode)
{
    int fl = mode[0] == 'r' ? O_RDONLY : mode[0] == 'w' ? O_WRONLY | O_CREAT | O_TRUNC : O_WRONLY | O_CREAT | O_APPEND;
    if (strchr(mode, '+')) fl = (fl & ~O_ACCMODE) | O_RDWR;
    if (strchr(mode, 'e')) fl |= O_CLOEXEC;
    if (strchr(mode, 'x')) fl |= O_EXCL;
    return fl;
}
FILE *gvx_r_fopen(const char *p, const char *mode)
{
    char g[VFS_PATH_MAX];
    int k = guest(AT_FDCWD, p, g, sizeof g);
    if (k < 0) return NULL;
    if (!k) return fopen(p, mode);
    int fd = g_open(g, fopen_flags(mode), 0666);
    if (fd < 0) return NULL;
    FILE *f = fdopen(fd, mode);
    if (!f) { int e = errno; gvx_r_close(fd); errno = e; }
    return f;
}
FILE *gvx_r_freopen(const char *p, const char *mode, FILE *f)
{
    char g[VFS_PATH_MAX];
    int k = p ? guest(AT_FDCWD, p, g, sizeof g) : 0;
    if (k < 0) return NULL;
    if (!k) return freopen(p, mode, f);
    int fd = g_open(g, fopen_flags(mode), 0666);
    if (fd < 0) return NULL;
    fflush(f);
    if (dup2(fd, fileno(f)) < 0) { gvx_r_close(fd); return NULL; }
    fd_copy(fd, fileno(f));
    gvx_r_close(fd);
    clearerr(f);
    return f;
}
int gvx_r_close(int fd)
{
    if (fd >= 0 && fd < MAXFD && fdt[fd].g) { free(fdt[fd].g); fdt[fd].g = NULL; }
    return close(fd);
}
int gvx_r_dup(int fd)
{
    int r = dup(fd);
    if (r >= 0) fd_copy(fd, r);
    return r;
}
int gvx_r_dup2(int fd, int to)
{
    int r = dup2(fd, to);
    if (r >= 0) fd_copy(fd, r);
    return r;
}
int gvx_r_fcntl(int fd, int cmd, ...)
{
    va_list ap; va_start(ap, cmd);
    void *arg = va_arg(ap, void *);     /* an int or a pointer, passed alike */
    va_end(ap);
    int r = fcntl(fd, cmd, arg);
#ifdef F_DUPFD_CLOEXEC
    if (r >= 0 && cmd == F_DUPFD_CLOEXEC) fd_copy(fd, r);
#endif
    if (r >= 0 && cmd == F_DUPFD) fd_copy(fd, r);
    return r;
}

/* ------------------------------------------------------------------ stat */
static void vstat_to_host(const struct vfs_stat *v, struct stat *st)
{
    memset(st, 0, sizeof *st);
    st->st_mode = (mode_t)v->mode;
    st->st_uid = v->uid;
    st->st_gid = v->gid;
    st->st_nlink = v->nlink ? v->nlink : 1;
    st->st_size = (off_t)v->size;
    st->st_ino = (ino_t)v->ino;
    st->st_dev = (dev_t)v->dev;
    ST_ATIME(st) = v->atime;
    ST_MTIME(st) = v->mtime;
    ST_CTIME(st) = v->ctime;
    st->st_blksize = 4096;
    st->st_blocks = (blkcnt_t)((v->size + 511) / 512);
}
/* a regular file's device and inode are its host file's, as fstat of a descriptor opened
   on it says (cp compares them) */
static int vstat(const char *g, struct stat *st, int follow)
{
    struct vfs_stat v;
    int r = follow ? vfs_stat(V, g, &v) : vfs_lstat(V, g, &v);
    if (r < 0) return -1;
    vstat_to_host(&v, st);
    struct vfs_res *res = malloc(sizeof *res);
    struct stat hs;
    if (res && S_ISREG(v.mode) && vfs_resolve(V, g, follow ? 0 : VFS_NOFOLLOW, res) == 0 && res->host[0] &&
        stat(res->host, &hs) == 0 && S_ISREG(hs.st_mode)) {
        st->st_dev = hs.st_dev;
        st->st_ino = hs.st_ino;
        st->st_rdev = hs.st_rdev;
    }
    free(res);
    return 0;
}
int gvx_r_stat(const char *p, struct stat *st)
{
    char g[VFS_PATH_MAX];
    GUEST(AT_FDCWD, p, g);
    return vstat(g, st, 1);
host:
    return stat(p, st);
}
int gvx_r_lstat(const char *p, struct stat *st)
{
    char g[VFS_PATH_MAX];
    GUEST(AT_FDCWD, p, g);
    return vstat(g, st, 0);
host:
    return lstat(p, st);
}
int gvx_r_fstat(int fd, struct stat *st)
{
    init();
    const char *g = active == 1 ? fd_guest(fd) : NULL;
    if (g) {
        struct stat hs;
        if (fstat(fd, &hs) < 0) return -1;
        char b[VFS_PATH_MAX];
        snprintf(b, sizeof b, "%s", g);
        if (vstat(b, st, 1) == 0) {
            /* the open file, whatever its name says now */
            st->st_dev = hs.st_dev;
            st->st_ino = hs.st_ino;
            st->st_size = hs.st_size;
            if (S_ISREG(hs.st_mode)) st->st_blocks = hs.st_blocks;
            return 0;
        }
        *st = hs;
        return 0;
    }
    return fstat(fd, st);
}
int gvx_r_fstatat(int dirfd, const char *p, struct stat *st, int flags)
{
#ifdef AT_EMPTY_PATH
    if ((flags & AT_EMPTY_PATH) && p && !*p) return gvx_r_fstat(dirfd, st);
#endif
    char g[VFS_PATH_MAX];
    GUEST(dirfd, p, g);
    return vstat(g, st, !(flags & AT_SYMLINK_NOFOLLOW));
host:
    return fstatat(dirfd, p, st, flags);
}
int gvx_r_statvfs(const char *p, struct statvfs *st)
{
    char g[VFS_PATH_MAX];
    GUEST(AT_FDCWD, p, g);
    {
        struct vfs_res *r = malloc(sizeof *r);
        if (!r) { errno = ENOMEM; return -1; }
        int rc = vfs_resolve(V, g, 0, r);
        if (rc == 0 && !r->exists) { errno = ENOENT; rc = -1; }
        if (rc == 0) rc = statvfs(r->host, st);
        free(r);
        return rc;
    }
host:
    return statvfs(p, st);
}
int gvx_r_access(const char *p, int mode)
{
    char g[VFS_PATH_MAX];
    GUEST(AT_FDCWD, p, g);
    return vfs_access(V, g, mode);
host:
    return access(p, mode);
}
int gvx_r_faccessat(int dirfd, const char *p, int mode, int flags)
{
    char g[VFS_PATH_MAX];
    GUEST(dirfd, p, g);
    return vfs_access(V, g, mode);
host:
    return faccessat(dirfd, p, mode, flags);
}

/* ------------------------------------------------------------------ changes */
int gvx_r_mkdir(const char *p, mode_t m) { return gvx_r_mkdirat(AT_FDCWD, p, m); }
int gvx_r_mkdirat(int dirfd, const char *p, mode_t m)
{
    char g[VFS_PATH_MAX];
    GUEST(dirfd, p, g);
    return vfs_mkdir(V, g, m);
host:
    return mkdirat(dirfd, p, m);
}
int gvx_r_rmdir(const char *p) { return gvx_r_unlinkat(AT_FDCWD, p, AT_REMOVEDIR); }
int gvx_r_unlink(const char *p) { return gvx_r_unlinkat(AT_FDCWD, p, 0); }
int gvx_r_unlinkat(int dirfd, const char *p, int flags)
{
    char g[VFS_PATH_MAX];
    GUEST(dirfd, p, g);
    return (flags & AT_REMOVEDIR) ? vfs_rmdir(V, g) : vfs_unlink(V, g);
host:
    return unlinkat(dirfd, p, flags);
}
int gvx_r_remove(const char *p)
{
    struct stat st;
    if (gvx_r_lstat(p, &st) < 0) return -1;
    return S_ISDIR(st.st_mode) ? gvx_r_rmdir(p) : gvx_r_unlink(p);
}
/* two paths: both the guest's, or both the host's (between them: EXDEV, which mv answers by
   copying) */
static int pair(int da, const char *a, int db, const char *b, char *ga, char *gb)
{
    int x = guest(da, a, ga, VFS_PATH_MAX), y = guest(db, b, gb, VFS_PATH_MAX);
    if (x < 0 || y < 0) return -1;
    if (x && y) return 1;
    if (x || y) { errno = EXDEV; return -1; }
    return 0;
}
int gvx_r_rename(const char *a, const char *b) { return gvx_r_renameat(AT_FDCWD, a, AT_FDCWD, b); }
int gvx_r_renameat(int da, const char *a, int db, const char *b)
{
    char ga[VFS_PATH_MAX], gb[VFS_PATH_MAX];
    int k = pair(da, a, db, b, ga, gb);
    if (k < 0) return -1;
    if (k) return vfs_rename(V, ga, gb);
    return renameat(da, a, db, b);
}
int gvx_r_link(const char *a, const char *b) { return gvx_r_linkat(AT_FDCWD, a, AT_FDCWD, b, 0); }
int gvx_r_linkat(int da, const char *a, int db, const char *b, int flags)
{
    char ga[VFS_PATH_MAX], gb[VFS_PATH_MAX];
    int k = pair(da, a, db, b, ga, gb);
    if (k < 0) return -1;
    if (k) return vfs_link(V, ga, gb);
    return linkat(da, a, db, b, flags);
}
int gvx_r_symlink(const char *t, const char *p) { return gvx_r_symlinkat(t, AT_FDCWD, p); }
int gvx_r_symlinkat(const char *t, int dirfd, const char *p)
{
    char g[VFS_PATH_MAX];
    GUEST(dirfd, p, g);
    return vfs_symlink(V, t, g);
host:
    return symlinkat(t, dirfd, p);
}
ssize_t gvx_r_readlink(const char *p, char *buf, size_t n) { return gvx_r_readlinkat(AT_FDCWD, p, buf, n); }
ssize_t gvx_r_readlinkat(int dirfd, const char *p, char *buf, size_t n)
{
    char g[VFS_PATH_MAX];
    GUEST(dirfd, p, g);
    return vfs_readlink(V, g, buf, n);
host:
    return readlinkat(dirfd, p, buf, n);
}
int gvx_r_chmod(const char *p, mode_t m) { return gvx_r_fchmodat(AT_FDCWD, p, m, 0); }
int gvx_r_fchmodat(int dirfd, const char *p, mode_t m, int flags)
{
    char g[VFS_PATH_MAX];
    GUEST(dirfd, p, g);
    return vfs_chmod(V, g, m);
host:
    return fchmodat(dirfd, p, m, flags);
}
int gvx_r_fchmod(int fd, mode_t m)
{
    init();
    const char *g = active == 1 ? fd_guest(fd) : NULL;
    if (g) { char b[VFS_PATH_MAX]; snprintf(b, sizeof b, "%s", g); return vfs_chmod(V, b, m); }
    return fchmod(fd, m);
}
int gvx_r_chown(const char *p, uid_t u, gid_t gr) { return gvx_r_fchownat(AT_FDCWD, p, u, gr, 0); }
int gvx_r_lchown(const char *p, uid_t u, gid_t gr) { return gvx_r_fchownat(AT_FDCWD, p, u, gr, AT_SYMLINK_NOFOLLOW); }
int gvx_r_fchownat(int dirfd, const char *p, uid_t u, gid_t gr, int flags)
{
    char g[VFS_PATH_MAX];
    GUEST(dirfd, p, g);
    return vfs_chown(V, g, u, gr, (flags & AT_SYMLINK_NOFOLLOW) ? VFS_NOFOLLOW : 0);
host:
    return fchownat(dirfd, p, u, gr, flags);
}
int gvx_r_fchown(int fd, uid_t u, gid_t gr)
{
    init();
    const char *g = active == 1 ? fd_guest(fd) : NULL;
    if (g) { char b[VFS_PATH_MAX]; snprintf(b, sizeof b, "%s", g); return vfs_chown(V, b, u, gr, 0); }
    return fchown(fd, u, gr);
}
int gvx_r_truncate(const char *p, off_t len)
{
    char g[VFS_PATH_MAX];
    GUEST(AT_FDCWD, p, g);
    return vfs_truncate(V, g, len);
host:
    return truncate(p, len);
}
int gvx_r_mkfifo(const char *p, mode_t m)
{
    char g[VFS_PATH_MAX];
    GUEST(AT_FDCWD, p, g);
    return vfs_mkfifo(V, g, m);
host:
    return mkfifo(p, m);
}
int gvx_r_mknod(const char *p, mode_t m, dev_t d) { return gvx_r_mknodat(AT_FDCWD, p, m, d); }
int gvx_r_mknodat(int dirfd, const char *p, mode_t m, dev_t d)
{
    char g[VFS_PATH_MAX];
    GUEST(dirfd, p, g);
    if (S_ISFIFO(m)) return vfs_mkfifo(V, g, m & 07777);
    errno = EPERM;      /* (no devices in the guest's view) */
    return -1;
host:
#ifdef __APPLE__
    if (dirfd == AT_FDCWD) return mknod(p, m, d);   /* (mknodat: macOS 13 and later only) */
#endif
    return mknodat(dirfd, p, m, d);
}

static int g_utimes(const char *g, const struct timespec ts[2])
{
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    int64_t at = now.tv_sec, mt = now.tv_sec;
    if (ts) {
        struct stat st;
        if ((ts[0].tv_nsec == UTIME_OMIT || ts[1].tv_nsec == UTIME_OMIT) && vstat(g, &st, 1) < 0) return -1;
        at = ts[0].tv_nsec == UTIME_OMIT ? ST_ATIME(&st) : ts[0].tv_nsec == UTIME_NOW ? now.tv_sec : ts[0].tv_sec;
        mt = ts[1].tv_nsec == UTIME_OMIT ? ST_MTIME(&st) : ts[1].tv_nsec == UTIME_NOW ? now.tv_sec : ts[1].tv_sec;
    }
    return vfs_utimes(V, g, at, mt);
}
int gvx_r_utimensat(int dirfd, const char *p, const struct timespec ts[2], int flags)
{
    if (!p) return gvx_r_futimens(dirfd, ts);
    char g[VFS_PATH_MAX];
    GUEST(dirfd, p, g);
    return g_utimes(g, ts);
host:
    return utimensat(dirfd, p, ts, flags);
}
int gvx_r_futimens(int fd, const struct timespec ts[2])
{
    init();
    const char *g = active == 1 ? fd_guest(fd) : NULL;
    if (g) { char b[VFS_PATH_MAX]; snprintf(b, sizeof b, "%s", g); return g_utimes(b, ts); }
    return futimens(fd, ts);
}
int gvx_r_utime(const char *p, const struct utimbuf *u)
{
    if (!u) return gvx_r_utimensat(AT_FDCWD, p, NULL, 0);
    struct timespec ts[2] = {{u->actime, 0}, {u->modtime, 0}};
    return gvx_r_utimensat(AT_FDCWD, p, ts, 0);
}
int gvx_r_utimes(const char *p, const struct timeval tv[2])
{
    if (!tv) return gvx_r_utimensat(AT_FDCWD, p, NULL, 0);
    struct timespec ts[2] = {{tv[0].tv_sec, tv[0].tv_usec * 1000}, {tv[1].tv_sec, tv[1].tv_usec * 1000}};
    return gvx_r_utimensat(AT_FDCWD, p, ts, 0);
}

char *gvx_r_realpath(const char *p, char *out)
{
    char g[VFS_PATH_MAX];
    int k = p ? guest(AT_FDCWD, p, g, sizeof g) : 0;
    if (k < 0) return NULL;
    if (!k) return realpath(p, out);
    struct vfs_res *r = malloc(sizeof *r);
    if (!r) { errno = ENOMEM; return NULL; }
    int rc = vfs_resolve(V, g, 0, r);
    if (rc == 0 && !r->exists) { errno = ENOENT; rc = -1; }
    char *res = NULL;
    if (rc == 0) {
        if (out) { snprintf(out, PATH_MAX, "%s", r->guest); res = out; }
        else res = strdup(r->guest);
    }
    free(r);
    return res;
}

/* temporary files: names tried in the guest's directory */
static int tmpname(char *tmpl, int tries)
{
    size_t l = strlen(tmpl);
    if (l < 6 || strcmp(tmpl + l - 6, "XXXXXX")) { errno = EINVAL; return -1; }
    static const char cs[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    uint64_t x = (uint64_t)ts.tv_nsec ^ ((uint64_t)getpid() << 20) ^ (uint64_t)tries * 0x9e3779b97f4a7c15ull;
    for (int i = 0; i < 6; i++) { x = x * 6364136223846793005ull + 1442695040888963407ull; tmpl[l - 6 + i] = cs[(x >> 33) % 62]; }
    return 0;
}
int gvx_r_mkstemp(char *tmpl)
{
    init();
    if (active != 1) return mkstemp(tmpl);
    for (int i = 0; i < 100; i++) {
        if (tmpname(tmpl, i) < 0) return -1;
        int fd = gvx_r_open(tmpl, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0 || errno != EEXIST) return fd;
    }
    errno = EEXIST;
    return -1;
}
char *gvx_r_mkdtemp(char *tmpl)
{
    init();
    if (active != 1) return mkdtemp(tmpl);
    for (int i = 0; i < 100; i++) {
        if (tmpname(tmpl, i) < 0) return NULL;
        if (gvx_r_mkdir(tmpl, 0700) == 0) return tmpl;
        if (errno != EEXIST) return NULL;
    }
    return NULL;
}

/* ------------------------------------------------------------------ working directory */
/* the host's own working directory follows the guest's where the host has the directory (a
   convenience only: every path is resolved against the guest's) */
static void host_cwd(void)
{
    struct vfs_res *r = malloc(sizeof *r);
    if (r && vfs_resolve(V, ".", 0, r) == 0 && r->host[0] && chdir(r->host) == 0) { }
    else if (chdir("/") < 0) { /* nothing better */ }
    free(r);
}
int gvx_r_chdir(const char *p)
{
    char g[VFS_PATH_MAX];
    GUEST(AT_FDCWD, p, g);
    if (vfs_chdir(V, g) < 0) return -1;
    host_cwd();
    return 0;
host:
    return chdir(p);
}
int gvx_r_fchdir(int fd)
{
    init();
    const char *g = active == 1 ? fd_guest(fd) : NULL;
    if (g) { char b[VFS_PATH_MAX]; snprintf(b, sizeof b, "%s", g); return gvx_r_chdir(b); }
    if (active == 1) { errno = EBADF; return -1; }
    return fchdir(fd);
}
char *gvx_r_getcwd(char *buf, size_t n)
{
    init();
    if (active != 1) return getcwd(buf, n);
    const char *c = vfs_getcwd(V);
    size_t l = strlen(c) + 1;
    if (!buf) {
        if (n && n < l) { errno = ERANGE; return NULL; }
        return strdup(c);
    }
    if (n < l) { errno = ERANGE; return NULL; }
    memcpy(buf, c, l);
    return buf;
}

/* ------------------------------------------------------------------ directories */
#define RDIR_MAGIC 0x47565244u
struct rdir {
    uint32_t magic;
    struct vfs_dir *d;
    int fd;
    char g[VFS_PATH_MAX];
    struct dirent de;
    struct rdir *next;
};
static struct rdir *rdirs;
static struct rdir *as_rdir(void *p)
{
    for (struct rdir *b = rdirs; b; b = b->next) if ((void *)b == p) return b;
    return NULL;
}
static DIR *g_opendir(const char *g, int fd)
{
    struct rdir *b = calloc(1, sizeof *b);
    if (!b) return NULL;
    b->d = vfs_opendir(V, g);
    if (!b->d) { int e = errno; free(b); errno = e; return NULL; }
    b->magic = RDIR_MAGIC;
    snprintf(b->g, sizeof b->g, "%s", g);
    b->fd = fd >= 0 ? fd : g_open(g, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
    b->next = rdirs;
    rdirs = b;
    return (DIR *)b;
}
DIR *gvx_r_opendir(const char *p)
{
    char g[VFS_PATH_MAX];
    int k = guest(AT_FDCWD, p, g, sizeof g);
    if (k < 0) return NULL;
    if (!k) return opendir(p);
    return g_opendir(g, -1);
}
DIR *gvx_r_fdopendir(int fd)
{
    init();
    const char *g = active == 1 ? fd_guest(fd) : NULL;
    if (g) { char b[VFS_PATH_MAX]; snprintf(b, sizeof b, "%s", g); return g_opendir(b, fd); }
    return fdopendir(fd);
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
struct dirent *gvx_r_readdir(DIR *dp)
{
    struct rdir *b = as_rdir(dp);
    if (!b) return readdir(dp);
    const struct vfs_dirent *e = vfs_readdir(b->d);
    if (!e) return NULL;
    memset(&b->de, 0, sizeof b->de);
    b->de.d_ino = name_ino(b->g, e->name);
#ifdef __linux__
    b->de.d_off = vfs_telldir(b->d);
#endif
    b->de.d_reclen = sizeof b->de;
    b->de.d_type = (unsigned char)dtype(e->type);
    snprintf(b->de.d_name, sizeof b->de.d_name, "%s", e->name);
#ifdef __APPLE__
    b->de.d_namlen = (uint16_t)strlen(b->de.d_name);
#endif
    return &b->de;
}
int gvx_r_closedir(DIR *dp)
{
    struct rdir *b = as_rdir(dp);
    if (!b) return closedir(dp);
    for (struct rdir **q = &rdirs; *q; q = &(*q)->next) if (*q == b) { *q = b->next; break; }
    vfs_closedir(b->d);
    if (b->fd >= 0) gvx_r_close(b->fd);
    free(b);
    return 0;
}
void gvx_r_rewinddir(DIR *dp)
{
    struct rdir *b = as_rdir(dp);
    if (!b) { rewinddir(dp); return; }
    vfs_rewinddir(b->d);
}
int gvx_r_dirfd(DIR *dp)
{
    struct rdir *b = as_rdir(dp);
    return b ? b->fd : dirfd(dp);
}
long gvx_r_telldir(DIR *dp)
{
    struct rdir *b = as_rdir(dp);
    return b ? vfs_telldir(b->d) : telldir(dp);
}
void gvx_r_seekdir(DIR *dp, long pos)
{
    struct rdir *b = as_rdir(dp);
    if (!b) { seekdir(dp, pos); return; }
    vfs_seekdir(b->d, pos);
}

/* ------------------------------------------------------------------ processes */
static void exec_log(const char *m)
{
    char p[VFS_PATH_MAX];
    gvx_layout_path(&L, L.logs, "gvsh.log", p, sizeof p);
    int fd = open(p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    char line[2 * VFS_PATH_MAX + 64];
    int n = snprintf(line, sizeof line, "[%d] %s\n", (int)getpid(), m);
    if (n > 0 && write(fd, line, (size_t)n) < 0) { /* best effort */ }
    close(fd);
}
int gvx_r_execve(const char *p, char *const argv[], char *const envp[])
{
    char g[VFS_PATH_MAX];
    GUEST(AT_FDCWD, p, g);
    gvx_exec_run(V, &L, g, argv, envp, exec_log);
    return -1;
host:
    return execve(p, argv, envp);
}
int gvx_r_execv(const char *p, char *const argv[]) { return gvx_r_execve(p, argv, environ); }
static int path_exec(const char *file, char *const argv[], char *const envp[])
{
    /* (the search is done here in and out of a session: execvpe is not portable) */
    if (strchr(file, '/')) return gvx_r_execve(file, argv, envp);
    const char *path = getenv("PATH");
    if (!path) path = "/usr/bin:/bin";
    int saw_eacces = 0;
    for (const char *d = path;;) {
        size_t l = strcspn(d, ":");
        char full[VFS_PATH_MAX];
        snprintf(full, sizeof full, "%.*s/%s", (int)l, l ? d : ".", file);
        struct stat st;
        if (gvx_r_stat(full, &st) == 0 && S_ISREG(st.st_mode)) {
            gvx_r_execve(full, argv, envp);
            if (errno == EACCES) saw_eacces = 1;
            else if (errno != ENOENT && errno != ENOTDIR) return -1;
        }
        if (!d[l]) break;
        d += l + 1;
    }
    errno = saw_eacces ? EACCES : ENOENT;
    return -1;
}
int gvx_r_execvp(const char *f, char *const argv[]) { return path_exec(f, argv, environ); }
#define ARGV_FROM_VA(first, ap, argv, n, max) do {                         \
        argv[0] = (char *)(first); n = 1;                                     \
        while (n < (max) - 1 && (argv[n] = va_arg(ap, char *))) n++;          \
        argv[n] = NULL;                                                       \
    } while (0)
int gvx_r_execl(const char *p, const char *a0, ...)
{
    char *argv[1024]; int n; va_list ap;
    va_start(ap, a0); ARGV_FROM_VA(a0, ap, argv, n, 1024); va_end(ap);
    return gvx_r_execve(p, argv, environ);
}
int gvx_r_execle(const char *p, const char *a0, ...)
{
    char *argv[1024]; int n; va_list ap;
    va_start(ap, a0); ARGV_FROM_VA(a0, ap, argv, n, 1024);
    char *const *envp = va_arg(ap, char *const *);
    va_end(ap);
    return gvx_r_execve(p, argv, envp);
}
int gvx_r_execlp(const char *f, const char *a0, ...)
{
    char *argv[1024]; int n; va_list ap;
    va_start(ap, a0); ARGV_FROM_VA(a0, ap, argv, n, 1024); va_end(ap);
    return path_exec(f, argv, environ);
}
/* popen, system: the command runs in the guest's /bin/sh */
static pid_t popen_pid[MAXFD];
FILE *gvx_r_popen(const char *cmd, const char *mode)
{
    init();
    if (active != 1) return popen(cmd, mode);
    int rd = mode[0] == 'r', p[2];
    if ((mode[0] != 'r' && mode[0] != 'w') || pipe(p) < 0) { if (mode[0] != 'r' && mode[0] != 'w') errno = EINVAL; return NULL; }
    pid_t pid = gvx_r_fork();
    if (pid < 0) { close(p[0]); close(p[1]); return NULL; }
    if (pid == 0) {
        dup2(rd ? p[1] : p[0], rd ? 1 : 0);
        close(p[0]); close(p[1]);
        gvx_r_execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    int keep = rd ? p[0] : p[1];
    close(rd ? p[1] : p[0]);
    FILE *f = fdopen(keep, rd ? "r" : "w");
    if (!f) { close(keep); return NULL; }
    if (keep < MAXFD) popen_pid[keep] = pid;
    return f;
}
int gvx_r_pclose(FILE *f)
{
    int fd = fileno(f);
    if (fd < 0 || fd >= MAXFD || !popen_pid[fd]) return pclose(f);
    pid_t pid = popen_pid[fd];
    popen_pid[fd] = 0;
    fclose(f);
    int st;
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return -1;
    return st;
}
int gvx_r_system(const char *cmd)
{
    init();
    if (active != 1) return system(cmd);
    if (!cmd) return 1;
    pid_t pid = gvx_r_fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        gvx_r_execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    int st;
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return -1;
    return st;
}

int gvx_r_chroot(const char *p)
{
    init();
    if (active != 1) return chroot(p);
    errno = EPERM;
    return -1;
}

/* extended attributes: none in the guest's view (the call fails as on a file system without) */
#define NOXATTR(p, hostcall) do {                                               \
        char g_[VFS_PATH_MAX];                                                  \
        int k_ = guest(AT_FDCWD, p, g_, sizeof g_);                             \
        if (k_ < 0) return -1;                                                  \
        if (!k_) return hostcall;                                               \
        errno = ENOTSUP;                                                        \
        return -1;                                                              \
    } while (0)
#ifdef __APPLE__
ssize_t gvx_r_getxattr(const char *p, const char *n, void *v, size_t s, unsigned pos, int o)
{ NOXATTR(p, getxattr(p, n, v, s, pos, o)); }
ssize_t gvx_r_listxattr(const char *p, char *l, size_t s, int o) { NOXATTR(p, listxattr(p, l, s, o)); }
int gvx_r_setxattr(const char *p, const char *n, const void *v, size_t s, unsigned pos, int o)
{ NOXATTR(p, setxattr(p, n, v, s, pos, o)); }
#else
ssize_t gvx_r_getxattr(const char *p, const char *n, void *v, size_t s) { NOXATTR(p, getxattr(p, n, v, s)); }
ssize_t gvx_r_lgetxattr(const char *p, const char *n, void *v, size_t s) { NOXATTR(p, lgetxattr(p, n, v, s)); }
ssize_t gvx_r_listxattr(const char *p, char *l, size_t s) { NOXATTR(p, listxattr(p, l, s)); }
ssize_t gvx_r_llistxattr(const char *p, char *l, size_t s) { NOXATTR(p, llistxattr(p, l, s)); }
int gvx_r_setxattr(const char *p, const char *n, const void *v, size_t s, int f) { NOXATTR(p, setxattr(p, n, v, s, f)); }
int gvx_r_lsetxattr(const char *p, const char *n, const void *v, size_t s, int f) { NOXATTR(p, lsetxattr(p, n, v, s, f)); }
/* a watch on a guest file is on the host file behind it */
int gvx_r_inotify_add_watch(int fd, const char *p, uint32_t mask)
{
    char g[VFS_PATH_MAX];
    GUEST(AT_FDCWD, p, g);
    {
        struct vfs_res *r = malloc(sizeof *r);
        if (!r) { errno = ENOMEM; return -1; }
        int rc = vfs_resolve(V, g, 0, r);
        if (rc == 0 && (!r->exists || !r->host[0])) { errno = ENOENT; rc = -1; }
        if (rc == 0) rc = inotify_add_watch(fd, r->host, mask);
        free(r);
        return rc;
    }
host:
    return inotify_add_watch(fd, p, mask);
}
#endif

/* every process of a session is in run/pids (the plan's section 6.3) */
pid_t gvx_r_fork(void)
{
    init();
    fflush(NULL);
    pid_t p = fork();
    if (p == 0 && active == 1) gvx_pid_register(pids, getpid());
    return p;
}

/* ------------------------------------------------------------------ credentials, accounts */
uid_t gvx_r_getuid(void) { init(); return (uid_t)vc[0]; }
uid_t gvx_r_geteuid(void) { init(); return (uid_t)vc[1]; }
gid_t gvx_r_getgid(void) { init(); return (gid_t)vc[2]; }
gid_t gvx_r_getegid(void) { init(); return (gid_t)vc[3]; }

/* the view's /etc/passwd and /etc/group, one entry at a time */
static char acc_line[1024];
static char *acc_mem[64];
static struct passwd pw;
static struct group gr;
static int acc_find(int group, const char *name, long id)
{
    FILE *f = gvx_r_fopen(group ? "/etc/group" : "/etc/passwd", "r");
    if (!f) return 0;
    while (fgets(acc_line, sizeof acc_line, f)) {
        acc_line[strcspn(acc_line, "\n")] = 0;
        char *fld[8] = {0};
        int nf = 0;
        for (char *s = acc_line; nf < 8; nf++) {
            fld[nf] = s;
            char *c = strchr(s, ':');
            if (!c) { nf++; break; }
            *c = 0;
            s = c + 1;
        }
        if (nf < (group ? 3 : 7)) continue;
        if (name ? strcmp(fld[0], name) : strtol(fld[2], NULL, 10) != id) continue;
        fclose(f);
        if (group) {
            gr.gr_name = fld[0]; gr.gr_passwd = fld[1]; gr.gr_gid = (gid_t)strtol(fld[2], NULL, 10);
            int k = 0;
            for (char *m = fld[3]; m && *m && k < 63;) {
                acc_mem[k++] = m;
                char *c = strchr(m, ',');
                if (!c) break;
                *c = 0;
                m = c + 1;
            }
            acc_mem[k] = NULL;
            gr.gr_mem = acc_mem;
        } else {
            pw.pw_name = fld[0]; pw.pw_passwd = fld[1];
            pw.pw_uid = (uid_t)strtol(fld[2], NULL, 10); pw.pw_gid = (gid_t)strtol(fld[3], NULL, 10);
            pw.pw_gecos = fld[4]; pw.pw_dir = fld[5]; pw.pw_shell = fld[6];
        }
        return 1;
    }
    fclose(f);
    return 0;
}
struct passwd *gvx_r_getpwnam(const char *n)
{
    init();
    if (active != 1) return getpwnam(n);
    return acc_find(0, n, 0) ? &pw : NULL;
}
struct passwd *gvx_r_getpwuid(uid_t u)
{
    init();
    if (active != 1) return getpwuid(u);
    return acc_find(0, NULL, (long)u) ? &pw : NULL;
}
struct group *gvx_r_getgrnam(const char *n)
{
    init();
    if (active != 1) return getgrnam(n);
    return acc_find(1, n, 0) ? &gr : NULL;
}
struct group *gvx_r_getgrgid(gid_t g)
{
    init();
    if (active != 1) return getgrgid(g);
    return acc_find(1, NULL, (long)g) ? &gr : NULL;
}

/* the reentrant forms: the entry found copied into the caller's buffer */
static char *put_str(char **b, size_t *left, const char *s)
{
    size_t l = strlen(s) + 1;
    if (l > *left) return NULL;
    char *r = memcpy(*b, s, l);
    *b += l; *left -= l;
    return r;
}
static int pw_copy(struct passwd *src, struct passwd *pw, char *buf, size_t n, struct passwd **res)
{
    *res = NULL;
    if (!src) return 0;
    *pw = *src;
    if (!(pw->pw_name = put_str(&buf, &n, src->pw_name)) || !(pw->pw_passwd = put_str(&buf, &n, src->pw_passwd)) ||
        !(pw->pw_gecos = put_str(&buf, &n, src->pw_gecos)) || !(pw->pw_dir = put_str(&buf, &n, src->pw_dir)) ||
        !(pw->pw_shell = put_str(&buf, &n, src->pw_shell)))
        return ERANGE;
    *res = pw;
    return 0;
}
static int gr_copy(struct group *src, struct group *g, char *buf, size_t n, struct group **res)
{
    *res = NULL;
    if (!src) return 0;
    *g = *src;
    int k = 0;
    while (src->gr_mem[k]) k++;
    size_t al = (size_t)(k + 1) * sizeof(char *), pad = (sizeof(char *) - (uintptr_t)buf % sizeof(char *)) % sizeof(char *);
    if (pad + al > n) return ERANGE;
    char **mem = (char **)(void *)(buf + pad);
    buf += pad + al; n -= pad + al;
    for (int i = 0; i < k; i++) if (!(mem[i] = put_str(&buf, &n, src->gr_mem[i]))) return ERANGE;
    mem[k] = NULL;
    g->gr_mem = mem;
    if (!(g->gr_name = put_str(&buf, &n, src->gr_name)) || !(g->gr_passwd = put_str(&buf, &n, src->gr_passwd))) return ERANGE;
    *res = g;
    return 0;
}
int gvx_r_getpwnam_r(const char *name, struct passwd *pw, char *buf, size_t n, struct passwd **res)
{
    init();
    if (active != 1) return getpwnam_r(name, pw, buf, n, res);
    return pw_copy(gvx_r_getpwnam(name), pw, buf, n, res);
}
int gvx_r_getpwuid_r(uid_t uid, struct passwd *pw, char *buf, size_t n, struct passwd **res)
{
    init();
    if (active != 1) return getpwuid_r(uid, pw, buf, n, res);
    return pw_copy(gvx_r_getpwuid(uid), pw, buf, n, res);
}
int gvx_r_getgrnam_r(const char *name, struct group *g, char *buf, size_t n, struct group **res)
{
    init();
    if (active != 1) return getgrnam_r(name, g, buf, n, res);
    return gr_copy(gvx_r_getgrnam(name), g, buf, n, res);
}
int gvx_r_getgrgid_r(gid_t gid, struct group *g, char *buf, size_t n, struct group **res)
{
    init();
    if (active != 1) return getgrgid_r(gid, g, buf, n, res);
    return gr_copy(gvx_r_getgrgid(gid), g, buf, n, res);
}
/* the supplementary groups: the virtual effective group only */
int gvx_r_getgroups(int n, gid_t *list)
{
    init();
    if (active != 1) return getgroups(n, list);
    if (n == 0) return 1;
    if (n < 1) { errno = EINVAL; return -1; }
    list[0] = (gid_t)vc[3];
    return 1;
}
/* a user's groups: gid and every group of the view's /etc/group that lists the user */
int gvx_r_getgrouplist(const char *user, gid_t gid, gid_t *groups, int *n)
{
    init();
    if (active != 1) {
#ifdef __APPLE__
        return getgrouplist(user, (int)gid, (int *)groups, n);
#else
        return getgrouplist(user, gid, groups, n);
#endif
    }
    int k = 0, max = *n;
    if (k < max) groups[k] = gid;
    k++;
    FILE *f = gvx_r_fopen("/etc/group", "r");
    char line[1024];
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        char *c1 = strchr(line, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL, *c3 = c2 ? strchr(c2 + 1, ':') : NULL;
        if (!c3) continue;
        gid_t g = (gid_t)strtol(c2 + 1, NULL, 10);
        if (g == gid) continue;
        for (char *m = strtok(c3 + 1, ","); m; m = strtok(NULL, ","))
            if (!strcmp(m, user)) { if (k < max) groups[k] = g; k++; break; }
    }
    if (f) fclose(f);
    int r = k <= max ? k : -1;
    *n = k;
    return r;
}
