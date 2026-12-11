/*
 * vfs.h - libgvxvfs: the guest's view of the file system.
 *
 * A guest (a translated Solaris program, gvsh, gvxctl acting for the guest) sees true
 * Solaris paths only.  This library composes that view from
 *
 *   lowers   the release, read-only: an optional directory layer for this session's
 *            generated files (run/gen) above the layers described by the release index
 *            (port-root, variants/sds, root), which is answered without touching the disk;
 *   uppers   writable host directories selected by a mount table (longest guest-path
 *            prefix): union (copy-up, whiteouts), plain (host directory as it is),
 *            volatile (a union whose upper dies with the session), file (one file),
 *            host (passthrough to the real machine) and dev (left to the runtime).
 *
 * All state is on disk; no daemon.  Every operation is ordered so that concurrent
 * processes and crashes leave a consistent view (see vfs.c).
 *
 * Errors: functions return -1 (or NULL) and set errno, the host's errno values.
 */
#ifndef GVX_VFS_H
#define GVX_VFS_H
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define VFS_PATH_MAX 4096
#define VFS_SYMLOOP_MAX 20

/* ------------------------------------------------------------------ the release index */
enum { VFS_T_FILE = 'f', VFS_T_DIR = 'd', VFS_T_LINK = 'l' };
enum { VFS_C_DATA = 0, VFS_C_CONFIG = 1, VFS_C_PROGRAM = 2 };
enum { VFS_F_PINNED = 1, VFS_F_ESCAPED = 2 };

/* one entry of the index (as stored in the file; read through vfs_idx_*) */
struct vfs_ientry {
    uint32_t name;          /* string table offset: the component's true name */
    uint32_t parent;        /* entry number of the parent directory (0 for the root) */
    uint32_t child_start;   /* directories: first child entry, children sorted by name */
    uint32_t child_count;
    uint32_t disk;          /* string table offset: path of the file inside its layer
                               (0: the guest path without its leading slash) */
    uint32_t link;          /* string table offset: symbolic link target */
    uint32_t native;        /* string table offset: native twin inside port-root (0: none) */
    uint8_t layer, type, klass, flags;
    uint32_t mode;          /* permission bits including setuid/setgid/sticky */
    uint32_t uid, gid;
    uint64_t size;
    int64_t mtime;
    uint8_t sha256[32];     /* regular files */
};

struct vfs_idx;
/* map an index file */
struct vfs_idx *vfs_idx_open(const char *path);
void vfs_idx_close(struct vfs_idx *ix);
uint32_t vfs_idx_count(const struct vfs_idx *ix);
const struct vfs_ientry *vfs_idx_entry(const struct vfs_idx *ix, uint32_t n);
const char *vfs_idx_str(const struct vfs_idx *ix, uint32_t off);
uint32_t vfs_idx_nlayers(const struct vfs_idx *ix);
const char *vfs_idx_layer(const struct vfs_idx *ix, uint32_t n);
/* the child NAME of directory entry DIR, or NULL */
const struct vfs_ientry *vfs_idx_child(const struct vfs_idx *ix, const struct vfs_ientry *dir, const char *name);
/* lookup of a guest path (absolute, normalized, no symbolic links followed) */
const struct vfs_ientry *vfs_idx_lookup(const struct vfs_idx *ix, const char *path);
/* the guest path of an entry (into buf) */
const char *vfs_idx_path(const struct vfs_idx *ix, const struct vfs_ientry *e, char *buf, size_t n);

/* Building an index: the layers are directories, bottom first; a layer's entry hides the
   same path of the layers below (a non-directory hides a directory's whole subtree).
   ATTRS (may be NULL) is a text file with one line per path that overrides what the
   disk says:  <guest path> <uid> <gid> <octal mode> <class: data|config|program>
   <flags: - or a comma list of: pinned> <native twin or ->   (tab or space separated).
   Escaped on-disk names (".gvx~<hex>", see vfs_disk_escape) are decoded to true names.
   Returns 0, or -1 with a message in err. */
struct vfs_build_layer { const char *name, *dir; };
int vfs_idx_build(const char *out, const struct vfs_build_layer *layers, int nlayers, const char *attrs,
                  char *err, size_t errlen);
/* The attributes file of a release (the input of vfs_idx_build): one line per file and
   directory of the layers (bottom first; the topmost wins), "path uid gid mode class - native".
   Owners and modes are the files' own; files an unprivileged build owns are root's; the
   owners files ("path uid gid" lines: what an unprivileged mock install could not give)
   override them.  class: program (SPARC programs and executable files) or data.  native:
   for a SPARC program with a file at NATIVE/<path> (port-root/.gvx-native), its twin.
   Returns 0, or -1 with a message in err. */
int vfs_attrs_make(const char *out, const struct vfs_build_layer *layers, int nlayers, const char *native,
                   const char *const *owners, int nowners, char *err, size_t errlen);
/* the manifest of an index (JSON, see the reorganization plan section 3.2) */
int vfs_idx_manifest(const struct vfs_idx *ix, const char *out, const char *head_json);

/* Apply the on-disk name rule to a directory tree (case-insensitive hosts): in every
   directory, of names equal ignoring case all but the first in byte order, and every
   name with a reserved prefix, are renamed to ".gvx~<hex>".  Returns the number renamed
   or -1. */
int vfs_disk_escape_tree(const char *dir);

/* ------------------------------------------------------------------ the view */
enum vfs_mount_kind { VFS_UNION, VFS_PLAIN, VFS_VOLATILE, VFS_FILE, VFS_HOST, VFS_DEV };
enum { VFS_CASEFOLD_AUTO, VFS_CASEFOLD_ON, VFS_CASEFOLD_OFF };

struct vfs_mount { const char *guest; enum vfs_mount_kind kind; const char *upper; };

struct vfs_params {
    const char *index;              /* index file (NULL: no release lowers) */
    const char *release;            /* directory the index's layer names are relative to */
    const char *gen;                /* generated-files layer above the index (NULL: none) */
    const struct vfs_mount *mounts; /* must include "/" */
    int nmounts;
    int casefold;                   /* VFS_CASEFOLD_* */
    uint32_t uid, gid;              /* owner of upper files that carry no metadata */
};

struct vfs;
struct vfs *vfs_new(const struct vfs_params *p);
void vfs_free(struct vfs *v);
/* the virtual credentials new files get (the calling process's effective ids) */
void vfs_set_creds(struct vfs *v, uint32_t uid, uint32_t gid);
int vfs_casefold_active(const struct vfs *v);
/* the release index of a view (NULL: none) */
struct vfs_idx *vfs_index(const struct vfs *v);
/* the host file of an index entry of the view's release (its layer's file); -1 if none */
int vfs_idx_host(struct vfs *v, const struct vfs_ientry *e, char *out, size_t n);

/* the virtual working directory */
int vfs_chdir(struct vfs *v, const char *path);
const char *vfs_getcwd(const struct vfs *v);
int vfs_set_cwd(struct vfs *v, const char *guest);   /* trusted value (exec: GVX_CWD) */

/* virtual stat: mode is S_IFMT | permission bits as the guest sees them */
struct vfs_stat {
    uint32_t mode, uid, gid, nlink;
    uint64_t size, ino, dev;
    int64_t atime, mtime, ctime;
    int layer;                      /* index layer number, -1 upper/host, -2 generated */
};

/* What a guest path resolves to */
struct vfs_res {
    char guest[VFS_PATH_MAX];       /* canonical guest path */
    char host[VFS_PATH_MAX];        /* host file ("" if none exists) */
    int exists;
    int kind;                       /* the mount kind */
    int from_upper;                 /* union: the entry is in the upper */
    int from_gen;
    const struct vfs_ientry *ie;    /* the index entry, if the lowers supply the file */
    const struct vfs_ientry *lower; /* the index entry at this path, visible or not */
    int pinned;
    char origin[VFS_PATH_MAX];      /* upper copy-up: the guest path it was copied from */
};

enum { VFS_NOFOLLOW = 1 };
int vfs_resolve(struct vfs *v, const char *path, int flags, struct vfs_res *r);

int vfs_open(struct vfs *v, const char *path, int oflags, mode_t mode);
int vfs_stat(struct vfs *v, const char *path, struct vfs_stat *st);
int vfs_lstat(struct vfs *v, const char *path, struct vfs_stat *st);
int vfs_access(struct vfs *v, const char *path, int amode);
int vfs_mkdir(struct vfs *v, const char *path, mode_t mode);
int vfs_rmdir(struct vfs *v, const char *path);
int vfs_unlink(struct vfs *v, const char *path);
int vfs_rename(struct vfs *v, const char *from, const char *to);
int vfs_link(struct vfs *v, const char *from, const char *to);
int vfs_symlink(struct vfs *v, const char *target, const char *path);
ssize_t vfs_readlink(struct vfs *v, const char *path, char *buf, size_t n);
int vfs_chmod(struct vfs *v, const char *path, mode_t mode);
int vfs_chown(struct vfs *v, const char *path, uint32_t uid, uint32_t gid, int flags);
int vfs_utimes(struct vfs *v, const char *path, int64_t atime, int64_t mtime);
int vfs_truncate(struct vfs *v, const char *path, off_t len);
int vfs_mkfifo(struct vfs *v, const char *path, mode_t mode);
/* the host file name for a new name the caller creates itself (a socket's bind): an
   existing upper or host file's name, or a fresh one in the parent's upper */
int vfs_newname(struct vfs *v, const char *path, char *host, size_t n);

/* directories: entries of the merged view, "." and ".." first */
struct vfs_dir;
struct vfs_dirent { const char *name; int type; /* VFS_T_*, or 's' socket, 'p' fifo, '?' */ };
struct vfs_dir *vfs_opendir(struct vfs *v, const char *path);
const struct vfs_dirent *vfs_readdir(struct vfs_dir *d);
void vfs_rewinddir(struct vfs_dir *d);
long vfs_telldir(struct vfs_dir *d);
void vfs_seekdir(struct vfs_dir *d, long pos);
void vfs_closedir(struct vfs_dir *d);

/* tracing (GVX_TRACE=files): a function that receives "op guest -> layer host" lines */
void vfs_set_trace(struct vfs *v, void (*fn)(const char *line));

/* ------------------------------------------------------------------ helpers (also for tests) */
/* lexical normalization of an absolute path (".", "..", "//"); returns 0 or -1 ENAMETOOLONG */
int vfs_normalize(const char *in, char *out, size_t n);
/* sha256 of a file (hex into out[65]) */
int vfs_sha256_file(const char *path, uint8_t out[32]);
void vfs_sha256_hex(const uint8_t h[32], char out[65]);
#endif
