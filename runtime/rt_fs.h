/*
 * rt_fs.h - the guest's file system as the runtime presents it.
 *
 * In a session (GVX_HOME and GVX_SESSION, set by gvxctl) every path a guest names is a
 * Solaris path of the view libgvxvfs composes from the release and the install's data
 * (vfs/layout.h); the runtime's own files live in the session's run/ directory.  Without a
 * session (the build's tools: the Xerox installer's helpers, the module translator) paths
 * are the host's as they are.
 *
 * The functions take guest path strings (absolute, or relative to the guest's working
 * directory) and return host results: descriptors usable by the guest, host struct stat
 * with the guest's owners and modes, -1 with the host's errno.
 */
#ifndef GVX_RT_FS_H
#define GVX_RT_FS_H
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/types.h>

struct vfs;
struct gvx_layout;
extern struct vfs *rt_vfs;              /* NULL: no session */
extern struct gvx_layout *rt_layout;

void rt_fs_init(void);                  /* at start (rt_host_init) */
void rt_fs_after_fork(void);            /* in a fork child */
void rt_fs_exit(void);                  /* before the process exits */
void rt_fs_set_creds(uint32_t uid, uint32_t gid);   /* owner of the files the guest creates */

int rt_fs_open(const char *p, int hflags, mode_t mode);
int rt_fs_stat(const char *p, struct stat *st, int follow);
int rt_fs_fstat(int fd, struct stat *st);           /* host fstat with the guest's owners/modes */
int rt_fs_access(const char *p, int amode);
int rt_fs_mkdir(const char *p, mode_t mode);
int rt_fs_rmdir(const char *p);
int rt_fs_unlink(const char *p);
int rt_fs_rename(const char *from, const char *to);
int rt_fs_link(const char *from, const char *to);
int rt_fs_symlink(const char *target, const char *p);
ssize_t rt_fs_readlink(const char *p, char *buf, size_t n);
int rt_fs_chmod(const char *p, mode_t mode);
int rt_fs_chown(const char *p, uint32_t uid, uint32_t gid, int follow);
int rt_fs_utime(const char *p, int64_t atime, int64_t mtime);   /* atime < 0: now */
int rt_fs_truncate(const char *p, off_t len);
int rt_fs_mknod(const char *p, mode_t mode, dev_t dev);
int rt_fs_chdir(const char *p);
int rt_fs_fchdir(int fd);
const char *rt_fs_getcwd(char *buf, size_t n);
int rt_fs_realpath(const char *p, char *out, size_t n);
/* the host file behind a guest path (for host interfaces that take a path: statvfs, Xrm,
   catopen, bind/connect).  create: the place a new file would be made (its directory made
   to exist).  Returns buf, or NULL with errno. */
const char *rt_fs_host(const char *p, int create, char *buf, size_t n);

/* descriptor bookkeeping: the guest path of descriptors rt_fs_open made */
void rt_fs_fd_closed(int fd);
void rt_fs_fd_dup(int from, int to);
const char *rt_fs_fd_path(int fd);

/* directories of the merged view */
struct rt_dir;
struct rt_dir *rt_fs_opendir(const char *p);
/* the next entry (NULL at the end); ino: a stable number for the name */
const char *rt_fs_readdir(struct rt_dir *d, uint64_t *ino, int *type);
long rt_fs_telldir(struct rt_dir *d);
void rt_fs_seekdir(struct rt_dir *d, long pos);
void rt_fs_closedir(struct rt_dir *d);
/* getdents on a directory descriptor rt_fs_open made: linux_dirent64 records into buf
   from position *pos (an entry index); returns bytes, 0 at the end, -1 if fd is not one
   of the view's directories (errno ENOTDIR) */
long rt_fs_getdents(int fd, char *buf, size_t lim, int64_t *pos);

/* ndbm(3) files: NAME.dir (the database: rt_libc.c keeps it as one file, written whole and
   renamed into place) and NAME.pag (opened, kept for the guest's descriptor).  A NAME.db
   left by a host ndbm (Berkeley DB names its one file so) becomes NAME.dir.  For writing,
   the .dir file is made the install's own (copy-up).  dirhost: the host path of NAME.dir;
   *pagfd: the guest descriptor of NAME.pag.  Returns 0 or -1 with errno. */
int rt_fs_dbm_files(const char *name, int accmode, int creat, mode_t mode, char *dirhost, size_t n, int *pagfd);

/* a runtime file: session: <run>/<rel>; otherwise <$TMPDIR or /tmp>/<fallback>.  The
   directory is made to exist.  Returns buf. */
const char *rt_run_path(const char *rel, const char *fallback, char *buf, size_t n);
/* a guest program to execute: see vfs/exec.h; argv and envp as execve takes them (envp
   gets the session's settings added).  Returns only on failure. */
int rt_fs_exec(const char *p, char **argv, char **envp);
#endif
