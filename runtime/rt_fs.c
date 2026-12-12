/*
 * rt_fs.c - the guest's file system as the runtime presents it (rt_fs.h).
 *
 * A session's view is libgvxvfs (vfs/vfs.h) over the install layout (vfs/layout.h).  The
 * library opens host descriptors of its own while it works (index, metadata, copy-up):
 * those are the runtime's and are made with the guest's descriptor limit lifted
 * (rt_nofile.h); a descriptor handed to the guest must be below its limit and must survive
 * exec as Solaris' do (libgvxvfs makes them close-on-exec).
 */
#include "host.h"
#include "rt_fs.h"
#include "vfs.h"
#include "layout.h"
#include "exec.h"
#include "pidreg.h"
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <utime.h>

/* from the rest of the runtime (stubs in the unit test) */
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void rt_nofile_lift(int on);
extern uint32_t rt_nofile_cur;
extern unsigned rt_trace;
#define RT_TR_FILES 32

struct vfs *rt_vfs;
static struct gvx_layout layout_storage;
struct gvx_layout *rt_layout;
static char pid_dir[VFS_PATH_MAX];

#define LIFT() rt_nofile_lift(1)
#define DROP() do { int e_ = errno; rt_nofile_lift(0); errno = e_; } while (0)

static void trace_line(const char *line) { rt_log("vfs: %s", line); }

void rt_fs_init(void)
{
    struct gvx_layout *L = &layout_storage;
    int s = gvx_layout_from_env(L);
    if (s < 0) { rt_log("GVX_SESSION/GVX_HOME malformed: running without the session's view"); return; }
    if (s == 0) return;
    LIFT();
    rt_vfs = gvx_layout_vfs(L, (uint32_t)getuid(), (uint32_t)getgid());
    DROP();
    if (!rt_vfs) { rt_log("cannot open the session's view (%s): %s", L->index, strerror(errno)); return; }
    rt_layout = L;
    if (rt_trace & RT_TR_FILES) vfs_set_trace(rt_vfs, trace_line);
    const char *cwd = getenv("GVX_CWD");
    if (!cwd || vfs_set_cwd(rt_vfs, cwd) < 0) vfs_set_cwd(rt_vfs, "/");
    gvx_layout_path(L, L->run, "pids", pid_dir, sizeof pid_dir);
    LIFT();
    gvx_pid_register(pid_dir, getpid());
    DROP();
}

void rt_fs_after_fork(void)
{
    if (!rt_vfs) return;
    LIFT();
    gvx_pid_register(pid_dir, getpid());
    DROP();
}

void rt_fs_exit(void)
{
    if (rt_vfs) gvx_pid_unregister(pid_dir, getpid());
}

void rt_fs_set_creds(uint32_t uid, uint32_t gid)
{
    if (rt_vfs) vfs_set_creds(rt_vfs, uid, gid);
}

/* ------------------------------------------------------------------ host data */
/* Solaris locations of host data the guest reads as it is (time zones, locales) */
static const char *host_data(const char *p, char *buf, size_t n)
{
    static const struct { const char *sol, *host; } remap[] = {
        {"/usr/share/lib/zoneinfo/", "/usr/share/zoneinfo/"},
        {"/usr/lib/locale/", "/usr/share/i18n/locales/"},
    };
    for (unsigned i = 0; i < sizeof remap / sizeof *remap; i++) {
        size_t l = strlen(remap[i].sol);
        if (!strncmp(p, remap[i].sol, l)) {
            snprintf(buf, n, "%s%s", remap[i].host, p + l);
            return buf;
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ descriptors */
#define MAXFD 1024
static struct { char *g; dev_t dev; ino_t ino; } fdg[MAXFD];
static struct { char *g; struct vfs_dir *d; } dl[MAXFD];   /* getdents listings */

static void fd_note(int fd, const char *guest)
{
    if (fd < 0 || fd >= MAXFD) return;
    free(fdg[fd].g);
    fdg[fd].g = NULL;
    struct stat st;
    if (fstat(fd, &st) < 0) return;
    fdg[fd].g = strdup(guest);
    fdg[fd].dev = st.st_dev;
    fdg[fd].ino = st.st_ino;
}
void rt_fs_fd_closed(int fd)
{
    if (fd < 0 || fd >= MAXFD) return;
    free(fdg[fd].g);
    fdg[fd].g = NULL;
    if (dl[fd].d) vfs_closedir(dl[fd].d);
    free(dl[fd].g);
    dl[fd].d = NULL;
    dl[fd].g = NULL;
}
void rt_fs_fd_dup(int from, int to)
{
    if (from < 0 || from >= MAXFD || to < 0 || to >= MAXFD || from == to) return;
    rt_fs_fd_closed(to);
    if (fdg[from].g) { fdg[to] = fdg[from]; fdg[to].g = strdup(fdg[from].g); }
}
/* a directory descriptor another process opened (PCR's processes pass descriptors to
   each other): its guest path from its host path */
static const char *fd_adopt(int fd, struct stat *st)
{
    char h[VFS_PATH_MAX], g[VFS_PATH_MAX];
    if (!rt_layout || fstat(fd, st) < 0 || !S_ISDIR(st->st_mode)) return NULL;
#if HOST_MACOS
    if (fcntl(fd, F_GETPATH, h) < 0) return NULL;
#else
    char l[64];
    snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
    ssize_t k = readlink(l, h, sizeof h - 1);
    if (k <= 0) return NULL;
    h[k] = 0;
#endif
    if (gvx_layout_guest_of_host(rt_layout, h, g, sizeof g) < 0) return NULL;
    fd_note(fd, g);
    if (rt_trace & RT_TR_FILES) rt_log("fd %d: directory %s (from another process)", fd, g);
    return fdg[fd].g;
}

/* the guest path of fd, if fd is still the file it was opened as */
static const char *fd_guest(int fd, struct stat *st)
{
    struct stat s;
    if (!st) st = &s;
    if (fd >= 0 && fd < MAXFD && !fdg[fd].g && rt_vfs) return fd_adopt(fd, st);
    if (fd < 0 || fd >= MAXFD || !fdg[fd].g) return NULL;
    if (fstat(fd, st) < 0 || st->st_dev != fdg[fd].dev || st->st_ino != fdg[fd].ino) {
        rt_fs_fd_closed(fd);
        return NULL;
    }
    return fdg[fd].g;
}
const char *rt_fs_fd_path(int fd) { return fd_guest(fd, NULL); }

/* canonical guest path of p (for the descriptor table), p itself if it does not resolve */
static void canon(const char *p, char *out, size_t n)
{
    struct vfs_res *r = malloc(sizeof *r);
    if (r && vfs_resolve(rt_vfs, p, 0, r) == 0) snprintf(out, n, "%s", r->guest);
    else if (p[0] == '/') snprintf(out, n, "%s", p);
    else snprintf(out, n, "%s/%s", vfs_getcwd(rt_vfs), p);
    free(r);
}

int rt_fs_open(const char *p, int fl, mode_t mode)
{
    char hb[VFS_PATH_MAX];
    const char *hd = host_data(p, hb, sizeof hb);
    if (!rt_vfs || hd) return open(hd ? hd : p, fl, mode);
    LIFT();
    int fd = vfs_open(rt_vfs, p, fl, mode);
    if (fd >= 0) {
        char g[VFS_PATH_MAX];
        canon(p, g, sizeof g);
        fd_note(fd, g);
    }
    DROP();
    if (fd < 0) return -1;
    if ((uint32_t)fd >= rt_nofile_cur) { rt_fs_fd_closed(fd); close(fd); errno = EMFILE; return -1; }
    fcntl(fd, F_SETFD, 0);   /* Solaris open(2) has no close-on-exec */
    return fd;
}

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
#if defined(__APPLE__)
    st->st_atimespec.tv_sec = v->atime; st->st_mtimespec.tv_sec = v->mtime; st->st_ctimespec.tv_sec = v->ctime;
#else
    st->st_atim.tv_sec = v->atime; st->st_mtim.tv_sec = v->mtime; st->st_ctim.tv_sec = v->ctime;
#endif
    st->st_blksize = 8192;
    st->st_blocks = (blkcnt_t)((v->size + 511) / 512);
}

int rt_fs_stat(const char *p, struct stat *st, int follow)
{
    char hb[VFS_PATH_MAX];
    const char *hd = host_data(p, hb, sizeof hb);
    if (!rt_vfs || hd) return follow ? stat(hd ? hd : p, st) : lstat(hd ? hd : p, st);
    struct vfs_stat v;
    LIFT();
    int r = follow ? vfs_stat(rt_vfs, p, &v) : vfs_lstat(rt_vfs, p, &v);
    DROP();
    if (r < 0) return -1;
    vstat_to_host(&v, st);
    if (S_ISCHR(v.mode) || S_ISBLK(v.mode)) {   /* devices: the host's device numbers */
        struct vfs_res *res = malloc(sizeof *res);
        struct stat hs;
        if (res && vfs_resolve(rt_vfs, p, follow ? 0 : VFS_NOFOLLOW, res) == 0 && res->host[0] &&
            (follow ? stat(res->host, &hs) : lstat(res->host, &hs)) == 0)
            st->st_rdev = hs.st_rdev;
        free(res);
    }
    return 0;
}

int rt_fs_fstat(int fd, struct stat *st)
{
    if (fstat(fd, st) < 0) return -1;
    if (!rt_vfs) return 0;
    struct stat cur;
    const char *g = fd_guest(fd, &cur);
    if (!g) return 0;
    struct vfs_stat v;
    LIFT();
    int r = vfs_stat(rt_vfs, g, &v);
    DROP();
    /* the guest's owner and permissions; size, times and identity are the open file's */
    if (r == 0 && (v.mode & S_IFMT) == (st->st_mode & S_IFMT)) {
        st->st_mode = (st->st_mode & S_IFMT) | (v.mode & 07777);
        st->st_uid = v.uid;
        st->st_gid = v.gid;
    }
    return 0;
}

#define VCALL(expr, hostexpr) do {                 \
        if (!rt_vfs) return (hostexpr);            \
        LIFT(); int r_ = (expr); DROP(); return r_; \
    } while (0)

int rt_fs_access(const char *p, int amode)
{
    char hb[VFS_PATH_MAX];
    const char *hd = host_data(p, hb, sizeof hb);
    if (hd) return access(hd, amode);
    VCALL(vfs_access(rt_vfs, p, amode), access(p, amode));
}
int rt_fs_mkdir(const char *p, mode_t mode) { VCALL(vfs_mkdir(rt_vfs, p, mode), mkdir(p, mode)); }
int rt_fs_rmdir(const char *p) { VCALL(vfs_rmdir(rt_vfs, p), rmdir(p)); }
int rt_fs_unlink(const char *p) { VCALL(vfs_unlink(rt_vfs, p), unlink(p)); }
int rt_fs_rename(const char *a, const char *b) { VCALL(vfs_rename(rt_vfs, a, b), rename(a, b)); }
int rt_fs_link(const char *a, const char *b) { VCALL(vfs_link(rt_vfs, a, b), linkat(AT_FDCWD, a, AT_FDCWD, b, 0)); }
int rt_fs_symlink(const char *t, const char *p) { VCALL(vfs_symlink(rt_vfs, t, p), symlink(t, p)); }
ssize_t rt_fs_readlink(const char *p, char *buf, size_t n)
{
    if (!rt_vfs) return readlink(p, buf, n);
    LIFT();
    ssize_t r = vfs_readlink(rt_vfs, p, buf, n);
    DROP();
    return r;
}
int rt_fs_chmod(const char *p, mode_t mode) { VCALL(vfs_chmod(rt_vfs, p, mode), chmod(p, mode)); }
int rt_fs_chown(const char *p, uint32_t uid, uint32_t gid, int follow)
{
    VCALL(vfs_chown(rt_vfs, p, uid, gid, follow ? 0 : VFS_NOFOLLOW),
          follow ? chown(p, (uid_t)uid, (gid_t)gid) : lchown(p, (uid_t)uid, (gid_t)gid));
}
int rt_fs_utime(const char *p, int64_t at, int64_t mt)
{
    if (at < 0) at = mt = (int64_t)time(NULL);
    struct utimbuf u = {.actime = (time_t)at, .modtime = (time_t)mt};
    VCALL(vfs_utimes(rt_vfs, p, at, mt), utime(p, &u));
}
int rt_fs_truncate(const char *p, off_t len) { VCALL(vfs_truncate(rt_vfs, p, len), truncate(p, len)); }
int rt_fs_mknod(const char *p, mode_t mode, dev_t dev)
{
    if (!rt_vfs) return mknod(p, mode, dev);
    if (!S_ISFIFO(mode)) { errno = EPERM; return -1; }   /* only FIFOs: a user cannot make devices */
    LIFT();
    int r = vfs_mkfifo(rt_vfs, p, mode & 07777);
    DROP();
    return r;
}
int rt_fs_chdir(const char *p) { VCALL(vfs_chdir(rt_vfs, p), chdir(p)); }
int rt_fs_fchdir(int fd)
{
    if (!rt_vfs) return fchdir(fd);
    const char *g = fd_guest(fd, NULL);
    if (!g) { errno = EBADF; return -1; }
    char gb[VFS_PATH_MAX];
    snprintf(gb, sizeof gb, "%s", g);
    VCALL(vfs_chdir(rt_vfs, gb), 0);
}
const char *rt_fs_getcwd(char *buf, size_t n)
{
    if (!rt_vfs) return getcwd(buf, n);
    const char *c = vfs_getcwd(rt_vfs);
    if (strlen(c) >= n) { errno = ERANGE; return NULL; }
    memcpy(buf, c, strlen(c) + 1);
    return buf;
}
int rt_fs_realpath(const char *p, char *out, size_t n)
{
    if (!rt_vfs) {
        char r[PATH_MAX];
        if (!realpath(p, r)) return -1;
        if (strlen(r) >= n) { errno = ENAMETOOLONG; return -1; }
        memcpy(out, r, strlen(r) + 1);
        return 0;
    }
    struct vfs_res *res = malloc(sizeof *res);
    if (!res) { errno = ENOMEM; return -1; }
    LIFT();
    int r = vfs_resolve(rt_vfs, p, 0, res);
    DROP();
    if (r == 0 && !res->exists) { errno = ENOENT; r = -1; }
    if (r == 0 && strlen(res->guest) >= n) { errno = ENAMETOOLONG; r = -1; }
    if (r == 0) memcpy(out, res->guest, strlen(res->guest) + 1);
    free(res);
    return r;
}

const char *rt_fs_host(const char *p, int create, char *buf, size_t n)
{
    char hb[VFS_PATH_MAX];
    const char *hd = host_data(p, hb, sizeof hb);
    if (!rt_vfs || hd) { snprintf(buf, n, "%s", hd ? hd : p); return buf; }
    struct vfs_res *res = malloc(sizeof *res);
    if (!res) { errno = ENOMEM; return NULL; }
    const char *ret = NULL;
    LIFT();
    if (vfs_resolve(rt_vfs, p, 0, res) == 0) {
        if (res->host[0] && (res->exists || !create)) { snprintf(buf, n, "%s", res->host); ret = buf; }
        else if (create && vfs_newname(rt_vfs, p, buf, n) == 0) ret = buf;
        else if (!create) errno = ENOENT;
    }
    DROP();
    free(res);
    return ret;
}

/* ------------------------------------------------------------------ directories */
struct rt_dir {
    struct vfs_dir *v;      /* session */
    DIR *h;                 /* no session */
};
static uint64_t name_ino(const char *dir, const char *name)
{
    uint64_t h = 1469598103934665603ull;
    for (const char *c = dir; *c; c++) h = (h ^ (uint8_t)*c) * 1099511628211ull;
    h = (h ^ '/') * 1099511628211ull;
    for (const char *c = name; *c; c++) h = (h ^ (uint8_t)*c) * 1099511628211ull;
    return (h & 0x7fffffffu) | 2;
}
struct rt_dir *rt_fs_opendir(const char *p)
{
    struct rt_dir *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    if (!rt_vfs) {
        if (!(d->h = opendir(p))) { free(d); return NULL; }
        return d;
    }
    LIFT();
    d->v = vfs_opendir(rt_vfs, p);
    DROP();
    if (!d->v) { free(d); return NULL; }
    return d;
}
static int vtype(int t)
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
const char *rt_fs_readdir(struct rt_dir *d, uint64_t *ino, int *type)
{
    if (d->h) {
        struct dirent *de = readdir(d->h);
        if (!de) return NULL;
        if (ino) *ino = de->d_ino;
        if (type) *type = de->d_type;
        return de->d_name;
    }
    const struct vfs_dirent *e = vfs_readdir(d->v);
    if (!e) return NULL;
    if (ino) *ino = name_ino("", e->name);
    if (type) *type = vtype(e->type);
    return e->name;
}
long rt_fs_telldir(struct rt_dir *d) { return d->h ? telldir(d->h) : vfs_telldir(d->v); }
void rt_fs_seekdir(struct rt_dir *d, long pos) { if (d->h) seekdir(d->h, pos); else vfs_seekdir(d->v, pos); }
void rt_fs_closedir(struct rt_dir *d)
{
    if (!d) return;
    if (d->h) closedir(d->h);
    if (d->v) vfs_closedir(d->v);
    free(d);
}

/* getdents: the listing of a descriptor's directory is taken when it is read from the
   start; later calls continue in it (positions are entry indexes) */
long rt_fs_getdents(int fd, char *buf, size_t lim, int64_t *pos)
{
    const char *g = rt_vfs ? fd_guest(fd, NULL) : NULL;
    if (!g) { errno = ENOTDIR; return -1; }
    if (*pos <= 0 || !dl[fd].d || !dl[fd].g || strcmp(dl[fd].g, g)) {
        if (dl[fd].d) vfs_closedir(dl[fd].d);
        free(dl[fd].g);
        dl[fd].g = strdup(g);
        LIFT();
        dl[fd].d = vfs_opendir(rt_vfs, g);
        DROP();
        if (!dl[fd].d) return -1;
        if (*pos < 0) *pos = 0;
    }
    vfs_seekdir(dl[fd].d, (long)*pos);
    long nr = 0;
    const struct vfs_dirent *e;
    for (;;) {
        long at = vfs_telldir(dl[fd].d);
        if (!(e = vfs_readdir(dl[fd].d))) break;
        size_t nl = strlen(e->name), rl = (19 + nl + 1 + 7) & ~(size_t)7;
        if ((size_t)nr + rl > lim) { vfs_seekdir(dl[fd].d, at); break; }
        char *q = buf + nr;
        uint64_t ino = name_ino(g, e->name);
        int64_t off = at + 1;
        uint16_t rl16 = (uint16_t)rl;
        memcpy(q, &ino, 8); memcpy(q + 8, &off, 8); memcpy(q + 16, &rl16, 2);
        q[18] = (char)vtype(e->type);
        memcpy(q + 19, e->name, nl + 1);
        nr += (long)rl;
        *pos = off;
    }
    return nr;
}

/* ------------------------------------------------------------------ ndbm */
static int g_exists(const char *p) { struct stat st; return rt_fs_stat(p, &st, 1) == 0; }

int rt_fs_dbm_files(const char *name, int accmode, int creat, mode_t mode, char *dirhost, size_t n, int *pagfd)
{
    char dir[VFS_PATH_MAX], db[VFS_PATH_MAX], pag[VFS_PATH_MAX];
    if (snprintf(dir, sizeof dir, "%s.dir", name) >= (int)sizeof dir) { errno = ENAMETOOLONG; return -1; }
    snprintf(db, sizeof db, "%s.db", name);
    snprintf(pag, sizeof pag, "%s.pag", name);
    if (!g_exists(dir) && g_exists(db) && rt_fs_rename(db, dir) < 0) return -1;
    if (!g_exists(dir)) {
        if (!creat) { errno = ENOENT; return -1; }
        int fd = rt_fs_open(dir, O_WRONLY | O_CREAT, mode);
        if (fd < 0) return -1;
        rt_fs_fd_closed(fd);
        close(fd);
    } else if (accmode != O_RDONLY) {
        /* written whole and renamed into place on the host: the install's own copy */
        int fd = rt_fs_open(dir, O_RDWR, 0);
        if (fd >= 0) { rt_fs_fd_closed(fd); close(fd); }
    }
    if (!rt_fs_host(dir, 0, dirhost, n)) return -1;
    int fd = rt_fs_open(pag, O_RDWR | O_CREAT, 0666);
    if (fd < 0) fd = rt_fs_open(pag, O_RDONLY, 0);
    if (fd < 0) return -1;
    *pagfd = fd;
    return 0;
}

/* ------------------------------------------------------------------ the runtime's files */
static int mkdirs(const char *p, mode_t mode)
{
    char b[VFS_PATH_MAX];
    snprintf(b, sizeof b, "%s", p);
    for (char *s = b + 1; *s; s++)
        if (*s == '/') { *s = 0; mkdir(b, mode); *s = '/'; }
    return mkdir(b, mode) == 0 || errno == EEXIST ? 0 : -1;
}
const char *rt_run_path(const char *rel, const char *fallback, char *buf, size_t n)
{
    if (rt_layout) snprintf(buf, n, "%s/%s", rt_layout->run, rel);
    else {
        const char *t = getenv("TMPDIR");
        snprintf(buf, n, "%s/%s", t && *t ? t : "/tmp", fallback);
    }
    char d[VFS_PATH_MAX];
    snprintf(d, sizeof d, "%s", buf);
    char *sl = strrchr(d, '/');
    if (sl && sl != d) { *sl = 0; mkdirs(d, 0700); }
    return buf;
}

/* ------------------------------------------------------------------ exec */
static void exec_log(const char *m) { rt_log("%s", m); }

int rt_fs_exec(const char *p, char **argv, char **envp)
{
    if (!rt_vfs) {
        fflush(NULL);
        execve(p, argv, envp);
        return -1;
    }
    /* (the process is replaced, or the attempt failed: the descriptors gvx_exec_run makes
       are short-lived) */
    LIFT();
    int r = gvx_exec_run(rt_vfs, rt_layout, p, argv, envp, exec_log);
    DROP();
    (void)r;
    if (errno == ENOENT || errno == EACCES || errno == ENOEXEC) {
        if (rt_trace) rt_log("execve(\"%s\"): %s", p, strerror(errno));
    }
    return -1;
}
