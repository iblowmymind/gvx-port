/*
 * redirect.h - source-level redirection of the C library's file system calls to the guest's
 * view (libgvxvfs), for programs compiled to run as guests (gvsh: dash, toybox and the
 * port's applets; the reorganization plan, section 8).
 *
 * Use: compile every source file of such a program with "-include vfs/redirect.h" and link
 * vfs/redirect.c and libgvxvfs.  The system headers below are included first, then each
 * call such as open(...), stat(...), opendir(...), execve(...) becomes gvx_r_open(...),
 * ... (function-like macros: struct tags such as "struct stat" are not renamed).
 *
 * In a session (GVX_HOME and GVX_SESSION set, as for every program a session starts) a path
 * is a guest path: relative to the guest's working directory (GVX_CWD at start), resolved
 * by libgvxvfs, owners and modes as the guest sees them, the session's virtual credentials
 * (GVX_VCRED), its account database (/etc/passwd and /etc/group of the view), execution by
 * the session's exec dispatch (vfs/exec.h).  Outside a session every call is the host's.
 *
 * Descriptors of the directories and files the program opened are remembered with their
 * guest paths (the *at calls, fstat, fchmod, fchdir, fdopendir).  A DIR * of the view is the
 * library's own object; readdir gives the merged listing.
 */
#ifndef GVX_REDIRECT_H
#define GVX_REDIRECT_H
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE 1
#endif
#endif
#include <sys/types.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <dirent.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <utime.h>

#ifdef __cplusplus
extern "C" {
#endif
int gvx_r_active(void);          /* 1: in a session (paths are the guest's) */
int gvx_r_open(const char *p, int flags, ...);
int gvx_r_openat(int dirfd, const char *p, int flags, ...);
int gvx_r_creat(const char *p, mode_t m);
FILE *gvx_r_fopen(const char *p, const char *mode);
FILE *gvx_r_freopen(const char *p, const char *mode, FILE *f);
int gvx_r_close(int fd);
int gvx_r_dup(int fd);
int gvx_r_dup2(int fd, int to);
int gvx_r_fcntl(int fd, int cmd, ...);
int gvx_r_stat(const char *p, struct stat *st);
int gvx_r_lstat(const char *p, struct stat *st);
int gvx_r_fstat(int fd, struct stat *st);
int gvx_r_fstatat(int dirfd, const char *p, struct stat *st, int flags);
int gvx_r_statvfs(const char *p, struct statvfs *st);
int gvx_r_access(const char *p, int mode);
int gvx_r_faccessat(int dirfd, const char *p, int mode, int flags);
int gvx_r_mkdir(const char *p, mode_t m);
int gvx_r_mkdirat(int dirfd, const char *p, mode_t m);
int gvx_r_rmdir(const char *p);
int gvx_r_unlink(const char *p);
int gvx_r_unlinkat(int dirfd, const char *p, int flags);
int gvx_r_remove(const char *p);
int gvx_r_rename(const char *a, const char *b);
int gvx_r_renameat(int da, const char *a, int db, const char *b);
int gvx_r_link(const char *a, const char *b);
int gvx_r_linkat(int da, const char *a, int db, const char *b, int flags);
int gvx_r_symlink(const char *t, const char *p);
int gvx_r_symlinkat(const char *t, int dirfd, const char *p);
ssize_t gvx_r_readlink(const char *p, char *buf, size_t n);
ssize_t gvx_r_readlinkat(int dirfd, const char *p, char *buf, size_t n);
int gvx_r_chmod(const char *p, mode_t m);
int gvx_r_fchmod(int fd, mode_t m);
int gvx_r_fchmodat(int dirfd, const char *p, mode_t m, int flags);
int gvx_r_chown(const char *p, uid_t u, gid_t g);
int gvx_r_lchown(const char *p, uid_t u, gid_t g);
int gvx_r_fchown(int fd, uid_t u, gid_t g);
int gvx_r_fchownat(int dirfd, const char *p, uid_t u, gid_t g, int flags);
int gvx_r_truncate(const char *p, off_t len);
int gvx_r_mkfifo(const char *p, mode_t m);
int gvx_r_mknod(const char *p, mode_t m, dev_t d);
int gvx_r_utime(const char *p, const struct utimbuf *u);
int gvx_r_utimes(const char *p, const struct timeval tv[2]);
int gvx_r_utimensat(int dirfd, const char *p, const struct timespec ts[2], int flags);
int gvx_r_futimens(int fd, const struct timespec ts[2]);
char *gvx_r_realpath(const char *p, char *out);
int gvx_r_chdir(const char *p);
int gvx_r_fchdir(int fd);
char *gvx_r_getcwd(char *buf, size_t n);
int gvx_r_mkstemp(char *tmpl);
char *gvx_r_mkdtemp(char *tmpl);
DIR *gvx_r_opendir(const char *p);
DIR *gvx_r_fdopendir(int fd);
struct dirent *gvx_r_readdir(DIR *d);
int gvx_r_closedir(DIR *d);
void gvx_r_rewinddir(DIR *d);
int gvx_r_dirfd(DIR *d);
long gvx_r_telldir(DIR *d);
void gvx_r_seekdir(DIR *d, long pos);
int gvx_r_execve(const char *p, char *const argv[], char *const envp[]);
int gvx_r_execv(const char *p, char *const argv[]);
int gvx_r_execvp(const char *f, char *const argv[]);
int gvx_r_execl(const char *p, const char *a0, ...);
int gvx_r_execlp(const char *f, const char *a0, ...);
int gvx_r_execle(const char *p, const char *a0, ...);
pid_t gvx_r_fork(void);
uid_t gvx_r_getuid(void);
uid_t gvx_r_geteuid(void);
gid_t gvx_r_getgid(void);
gid_t gvx_r_getegid(void);
struct passwd *gvx_r_getpwnam(const char *name);
struct passwd *gvx_r_getpwuid(uid_t uid);
struct group *gvx_r_getgrnam(const char *name);
struct group *gvx_r_getgrgid(gid_t gid);
int gvx_r_getpwnam_r(const char *name, struct passwd *pw, char *buf, size_t n, struct passwd **res);
int gvx_r_getpwuid_r(uid_t uid, struct passwd *pw, char *buf, size_t n, struct passwd **res);
int gvx_r_getgrnam_r(const char *name, struct group *gr, char *buf, size_t n, struct group **res);
int gvx_r_getgrgid_r(gid_t gid, struct group *gr, char *buf, size_t n, struct group **res);
int gvx_r_getgroups(int n, gid_t *list);
int gvx_r_getgrouplist(const char *user, gid_t gid, gid_t *groups, int *n);
int gvx_r_mknodat(int dirfd, const char *p, mode_t m, dev_t d);
FILE *gvx_r_popen(const char *cmd, const char *mode);
int gvx_r_pclose(FILE *f);
int gvx_r_system(const char *cmd);
int gvx_r_chroot(const char *p);
/* extended attributes: the guest's files have none */
#ifdef __APPLE__
ssize_t gvx_r_getxattr(const char *p, const char *n, void *v, size_t s, unsigned pos, int o);
ssize_t gvx_r_listxattr(const char *p, char *l, size_t s, int o);
int gvx_r_setxattr(const char *p, const char *n, const void *v, size_t s, unsigned pos, int o);
#else
ssize_t gvx_r_getxattr(const char *p, const char *n, void *v, size_t s);
ssize_t gvx_r_lgetxattr(const char *p, const char *n, void *v, size_t s);
ssize_t gvx_r_listxattr(const char *p, char *l, size_t s);
ssize_t gvx_r_llistxattr(const char *p, char *l, size_t s);
int gvx_r_setxattr(const char *p, const char *n, const void *v, size_t s, int f);
int gvx_r_lsetxattr(const char *p, const char *n, const void *v, size_t s, int f);
int gvx_r_inotify_add_watch(int fd, const char *p, uint32_t mask);
#endif
#ifdef __cplusplus
}
#endif

#ifndef GVX_REDIRECT_IMPL
#define open(...) gvx_r_open(__VA_ARGS__)
#define openat(...) gvx_r_openat(__VA_ARGS__)
#define creat(p, m) gvx_r_creat(p, m)
#define fopen(p, m) gvx_r_fopen(p, m)
#define freopen(p, m, f) gvx_r_freopen(p, m, f)
#define close(fd) gvx_r_close(fd)
#define dup(fd) gvx_r_dup(fd)
#define dup2(fd, to) gvx_r_dup2(fd, to)
#define fcntl(...) gvx_r_fcntl(__VA_ARGS__)
#define stat(p, st) gvx_r_stat(p, st)
#define lstat(p, st) gvx_r_lstat(p, st)
#define fstat(fd, st) gvx_r_fstat(fd, st)
#define fstatat(d, p, st, f) gvx_r_fstatat(d, p, st, f)
#define statvfs(p, st) gvx_r_statvfs(p, st)
#define access(p, m) gvx_r_access(p, m)
#define faccessat(d, p, m, f) gvx_r_faccessat(d, p, m, f)
#define mkdir(p, m) gvx_r_mkdir(p, m)
#define mkdirat(d, p, m) gvx_r_mkdirat(d, p, m)
#define rmdir(p) gvx_r_rmdir(p)
#define unlink(p) gvx_r_unlink(p)
#define unlinkat(d, p, f) gvx_r_unlinkat(d, p, f)
#define remove(p) gvx_r_remove(p)
#define rename(a, b) gvx_r_rename(a, b)
#define renameat(da, a, db, b) gvx_r_renameat(da, a, db, b)
#define link(a, b) gvx_r_link(a, b)
#define linkat(da, a, db, b, f) gvx_r_linkat(da, a, db, b, f)
#define symlink(t, p) gvx_r_symlink(t, p)
#define symlinkat(t, d, p) gvx_r_symlinkat(t, d, p)
#define readlink(p, b, n) gvx_r_readlink(p, b, n)
#define readlinkat(d, p, b, n) gvx_r_readlinkat(d, p, b, n)
#define chmod(p, m) gvx_r_chmod(p, m)
#define fchmod(fd, m) gvx_r_fchmod(fd, m)
#define fchmodat(d, p, m, f) gvx_r_fchmodat(d, p, m, f)
#define chown(p, u, g) gvx_r_chown(p, u, g)
#define lchown(p, u, g) gvx_r_lchown(p, u, g)
#define fchown(fd, u, g) gvx_r_fchown(fd, u, g)
#define fchownat(d, p, u, g, f) gvx_r_fchownat(d, p, u, g, f)
#define truncate(p, l) gvx_r_truncate(p, l)
#define mkfifo(p, m) gvx_r_mkfifo(p, m)
#define mknod(p, m, d) gvx_r_mknod(p, m, d)
#define utime(p, u) gvx_r_utime(p, u)
#define utimes(p, t) gvx_r_utimes(p, t)
#define utimensat(d, p, t, f) gvx_r_utimensat(d, p, t, f)
#define futimens(fd, t) gvx_r_futimens(fd, t)
#define realpath(p, o) gvx_r_realpath(p, o)
#define chdir(p) gvx_r_chdir(p)
#define fchdir(fd) gvx_r_fchdir(fd)
#define getcwd(b, n) gvx_r_getcwd(b, n)
#define mkstemp(t) gvx_r_mkstemp(t)
#define mkdtemp(t) gvx_r_mkdtemp(t)
#define opendir(p) gvx_r_opendir(p)
#define fdopendir(fd) gvx_r_fdopendir(fd)
#define readdir(d) gvx_r_readdir(d)
#define closedir(d) gvx_r_closedir(d)
#define rewinddir(d) gvx_r_rewinddir(d)
#define dirfd(d) gvx_r_dirfd(d)
#define telldir(d) gvx_r_telldir(d)
#define seekdir(d, p) gvx_r_seekdir(d, p)
#define execve(p, a, e) gvx_r_execve(p, a, e)
#define execv(p, a) gvx_r_execv(p, a)
#define execvp(f, a) gvx_r_execvp(f, a)
#define execl(...) gvx_r_execl(__VA_ARGS__)
#define execlp(...) gvx_r_execlp(__VA_ARGS__)
#define execle(...) gvx_r_execle(__VA_ARGS__)
#define fork() gvx_r_fork()
#define vfork() gvx_r_fork()
#define getuid() gvx_r_getuid()
#define geteuid() gvx_r_geteuid()
#define getgid() gvx_r_getgid()
#define getegid() gvx_r_getegid()
#define getpwnam(n) gvx_r_getpwnam(n)
#define getpwuid(u) gvx_r_getpwuid(u)
#define getgrnam(n) gvx_r_getgrnam(n)
#define getgrgid(g) gvx_r_getgrgid(g)
#define getpwnam_r(n, p, b, l, r) gvx_r_getpwnam_r(n, p, b, l, r)
#define getpwuid_r(u, p, b, l, r) gvx_r_getpwuid_r(u, p, b, l, r)
#define getgrnam_r(n, g, b, l, r) gvx_r_getgrnam_r(n, g, b, l, r)
#define getgrgid_r(i, g, b, l, r) gvx_r_getgrgid_r(i, g, b, l, r)
#define getgroups(n, l) gvx_r_getgroups(n, l)
#define getgrouplist(u, g, l, n) gvx_r_getgrouplist(u, g, l, n)
#define mknodat(d, p, m, v) gvx_r_mknodat(d, p, m, v)
#define popen(c, m) gvx_r_popen(c, m)
#define pclose(f) gvx_r_pclose(f)
#define system(c) gvx_r_system(c)
#define chroot(p) gvx_r_chroot(p)
#ifdef __APPLE__
#define getxattr(p, n, v, s, pos, o) gvx_r_getxattr(p, n, v, s, pos, o)
#define listxattr(p, l, s, o) gvx_r_listxattr(p, l, s, o)
#define setxattr(p, n, v, s, pos, o) gvx_r_setxattr(p, n, v, s, pos, o)
#else
#define getxattr(p, n, v, s) gvx_r_getxattr(p, n, v, s)
#define lgetxattr(p, n, v, s) gvx_r_lgetxattr(p, n, v, s)
#define listxattr(p, l, s) gvx_r_listxattr(p, l, s)
#define llistxattr(p, l, s) gvx_r_llistxattr(p, l, s)
#define setxattr(p, n, v, s, f) gvx_r_setxattr(p, n, v, s, f)
#define lsetxattr(p, n, v, s, f) gvx_r_lsetxattr(p, n, v, s, f)
#define inotify_add_watch(fd, p, m) gvx_r_inotify_add_watch(fd, p, m)
#endif
#endif
#endif
