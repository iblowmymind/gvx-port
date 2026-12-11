/* vfs_fixture.h - a small release (two layers and an index) and session directories for the
 * libgvxvfs tests and the differential fuzz.  Everything lives in a fresh temporary
 * directory, removed by fx_cleanup().
 *
 *   layer 0 "root":       /etc/passwd, /etc/motd, /opt/app/bin/prog (program), /opt/app/lib/
 *                         libx.so, /opt/app/data/{a,b,sub/c}, /lnk/abs -> /opt/app/lib,
 *                         /lnk/rel -> ../etc/motd, /lnk/dangling -> /nowhere, /usr/bin/tool
 *   layer 1 "port-root":  /opt/app/bin/prog (replaces layer 0's), /opt/app/bin/native
 *                         (pinned), /etc/motd (replaces), /opt/app/data/d
 *   mounts:               /            union    <tmp>/data/root
 *                         /tmp         volatile <tmp>/run/tmp
 *                         /var/plain   plain    <tmp>/data/plain
 *                         /etc/hosts.conf  file  <tmp>/data/hosts.conf
 *                         /hosthome    host     <tmp>/hosthome
 *                         /dev         dev
 */
#ifndef GVX_VFS_FIXTURE_H
#define GVX_VFS_FIXTURE_H
#include "vfs.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

struct fixture {
    char dir[512];
    char path[1024];
    struct vfs_mount mounts[6];
    char upath[6][600];
    struct vfs_params p;
    char idx[600], rel[600];
};

static inline void fx_write(const char *path, const char *text)
{
    char d[1024];
    snprintf(d, sizeof d, "%s", path);
    for (char *s = d + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(d, 0755); *s = '/'; }
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); exit(2); }
    fputs(text, f);
    fclose(f);
}

static inline const char *fxp(struct fixture *f, const char *rel)
{
    snprintf(f->path, sizeof f->path, "%s/%s", f->dir, rel);
    return f->path;
}

static inline void fx_mkdirs(const char *p)
{
    char d[1100];
    snprintf(d, sizeof d, "%.1024s/", p);
    for (char *s = d + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(d, 0755); *s = '/'; }
}

static inline void fx_rm(const char *p)
{
    struct stat st;
    if (lstat(p, &st) < 0) return;
    if (S_ISDIR(st.st_mode)) {
        chmod(p, 0700);
        char cmd[1200];
        snprintf(cmd, sizeof cmd, "chmod -R u+rwx '%s' 2>/dev/null; rm -rf '%s'", p, p);
        if (system(cmd) != 0) fprintf(stderr, "could not remove %s\n", p);
    } else unlink(p);
}

/* a release file, unless a test has put its own there */
static inline void fx_seed(const char *path, const char *text)
{
    struct stat st;
    if (lstat(path, &st) < 0) fx_write(path, text);
}

/* the release (layers + index, rebuilt from what the layers hold); attrs: extra attribute lines (may be NULL) */
static inline void fx_release(struct fixture *f, const char *attrs_extra)
{
    fx_seed(fxp(f, "rel/root/etc/passwd"), "root:x:0:0::/:/sbin/sh\n");
    fx_seed(fxp(f, "rel/root/etc/motd"), "old motd\n");
    fx_seed(fxp(f, "rel/root/opt/app/bin/prog"), "sparc program\n");
    fx_seed(fxp(f, "rel/root/opt/app/lib/libx.so"), "lib\n");
    fx_seed(fxp(f, "rel/root/opt/app/data/a"), "A\n");
    fx_seed(fxp(f, "rel/root/opt/app/data/b"), "B\n");
    fx_seed(fxp(f, "rel/root/opt/app/data/sub/c"), "C\n");
    fx_seed(fxp(f, "rel/root/usr/bin/tool"), "tool\n");
    fx_mkdirs(fxp(f, "rel/root/lnk"));
    unlink(fxp(f, "rel/root/lnk/abs"));
    unlink(fxp(f, "rel/root/lnk/rel"));
    unlink(fxp(f, "rel/root/lnk/dangling"));
    if (symlink("/opt/app/lib", fxp(f, "rel/root/lnk/abs")) < 0 ||
        symlink("../etc/motd", fxp(f, "rel/root/lnk/rel")) < 0 ||
        symlink("/nowhere", fxp(f, "rel/root/lnk/dangling")) < 0) { perror("symlink"); exit(2); }
    fx_seed(fxp(f, "rel/port-root/opt/app/bin/prog"), "native program\n");
    fx_write(fxp(f, "rel/port-root/opt/app/bin/native"), "pinned native\n");
    fx_write(fxp(f, "rel/port-root/etc/motd"), "new motd\n");
    fx_write(fxp(f, "rel/port-root/opt/app/data/d"), "D\n");
    char attrs[4096];
    snprintf(attrs, sizeof attrs,
             "/opt/app/bin/prog 0 2 0755 program - -\n"
             "/opt/app/bin/native 0 2 0755 program pinned -\n"
             "/usr/bin/tool 0 0 0755 program - -\n"
             "/etc/passwd 0 3 0644 config - -\n"
             "%s", attrs_extra ? attrs_extra : "");
    fx_write(fxp(f, "rel/attrs"), attrs);
    struct vfs_build_layer layers[2];
    char l0[600], l1[600], a[600], err[512];
    snprintf(l0, sizeof l0, "%s/rel/root", f->dir);
    snprintf(l1, sizeof l1, "%s/rel/port-root", f->dir);
    snprintf(a, sizeof a, "%s/rel/attrs", f->dir);
    layers[0].name = "root"; layers[0].dir = l0;
    layers[1].name = "port-root"; layers[1].dir = l1;
    snprintf(f->idx, sizeof f->idx, "%s/rel/vfs.idx", f->dir);
    snprintf(f->rel, sizeof f->rel, "%s/rel", f->dir);
    if (vfs_idx_build(f->idx, layers, 2, a, err, sizeof err) < 0) { fprintf(stderr, "index: %s\n", err); exit(2); }
}

static inline struct vfs *fx_open(struct fixture *f, int casefold)
{
    static const char *const guests[] = {"/", "/tmp", "/var/plain", "/etc/hosts.conf", "/hosthome", "/dev"};
    static const enum vfs_mount_kind kinds[] = {VFS_UNION, VFS_VOLATILE, VFS_PLAIN, VFS_FILE, VFS_HOST, VFS_DEV};
    static const char *const uppers[] = {"data/root", "run/tmp", "data/plain", "data/hosts.conf", "hosthome", NULL};
    for (int i = 0; i < 6; i++) {
        f->mounts[i].guest = guests[i];
        f->mounts[i].kind = kinds[i];
        if (uppers[i]) {
            snprintf(f->upath[i], sizeof f->upath[i], "%s/%s", f->dir, uppers[i]);
            f->mounts[i].upper = f->upath[i];
        } else f->mounts[i].upper = NULL;
    }
    memset(&f->p, 0, sizeof f->p);
    f->p.index = f->idx;
    f->p.release = f->rel;
    f->p.mounts = f->mounts;
    f->p.nmounts = 6;
    f->p.casefold = casefold;
    f->p.uid = 1000;
    f->p.gid = 1000;
    return vfs_new(&f->p);
}

/* a fresh fixture: release built, session directories made */
static inline void fx_init(struct fixture *f, const char *attrs_extra)
{
    const char *t = getenv("TMPDIR");
    snprintf(f->dir, sizeof f->dir, "%s/gvxvfs.XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(f->dir)) { perror("mkdtemp"); exit(2); }
    fx_release(f, attrs_extra);
    fx_mkdirs(fxp(f, "data/root"));
    fx_mkdirs(fxp(f, "run/tmp"));
    fx_mkdirs(fxp(f, "data/plain"));
    fx_write(fxp(f, "data/plain/existing"), "plain file\n");
    fx_write(fxp(f, "data/hosts.conf"), "hosts\n");
    fx_mkdirs(fxp(f, "hosthome/user"));
    fx_write(fxp(f, "hosthome/user/doc.txt"), "host doc\n");
}

static inline void fx_cleanup(struct fixture *f)
{
    if (!getenv("TEST_KEEP")) fx_rm(f->dir);
}

/* read a whole (small) file through the vfs; "" with errno on failure */
static inline const char *fx_cat(struct vfs *v, const char *path)
{
    static char buf[4096];
    buf[0] = 0;
    int fd = vfs_open(v, path, O_RDONLY, 0);
    if (fd < 0) return "<ERR>";
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    buf[n > 0 ? n : 0] = 0;
    return buf;
}

static inline int fx_put(struct vfs *v, const char *path, const char *text, int flags)
{
    int fd = vfs_open(v, path, O_WRONLY | O_CREAT | flags, 0644);
    if (fd < 0) return -1;
    ssize_t l = (ssize_t)strlen(text);
    int r = write(fd, text, (size_t)l) == l ? 0 : -1;
    close(fd);
    return r;
}

/* the names of a directory (sorted, space separated, without . and ..) */
static inline int fx_cmp(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }
static inline const char *fx_ls(struct vfs *v, const char *path)
{
    static char out[8192];
    const char *names[512];
    int n = 0;
    struct vfs_dir *d = vfs_opendir(v, path);
    if (!d) { snprintf(out, sizeof out, "<ERR %d>", errno); return out; }
    const struct vfs_dirent *de;
    char *store = malloc(65536), *s = store;
    while ((de = vfs_readdir(d)) && n < 512) {
        if (!strcmp(de->name, ".") || !strcmp(de->name, "..")) continue;
        strcpy(s, de->name);
        names[n++] = s;
        s += strlen(s) + 1;
    }
    vfs_closedir(d);
    qsort(names, (size_t)n, sizeof *names, fx_cmp);
    out[0] = 0;
    for (int i = 0; i < n; i++) {
        if (i) strcat(out, " ");
        strcat(out, names[i]);
    }
    free(store);
    return out;
}
#endif
