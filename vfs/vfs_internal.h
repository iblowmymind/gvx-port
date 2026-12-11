/* vfs_internal.h - shared between the parts of libgvxvfs */
#ifndef GVX_VFS_INTERNAL_H
#define GVX_VFS_INTERNAL_H
#include "vfs.h"
#include <stdint.h>

#define VFS_IDX_MAGIC "GVXIDX1\n"
#define VFS_IDX_VERSION 1

struct vfs_idx_header {
    char magic[8];
    uint32_t version, endian;       /* endian: 0x01020304 as written */
    uint32_t nentries, nlayers;
    uint64_t entries_off, layers_off, strtab_off, strtab_len, file_len;
};

/* reserved on-disk names in uppers */
#define VFS_WH_PREFIX ".wh."
#define VFS_ESC_PREFIX ".gvx~"
#define VFS_OPAQUE ".wh..opq"
/* the directory of native twins at the top of port-root (not in the guest's view) */
#define VFS_NATIVE_DIR ".gvx-native"

/* on-disk names (vfs_disk.c) */
int vfs_name_reserved(const char *name);
void vfs_name_escape(const char *name, char *out, size_t n);       /* ".gvx~" + hex */
int vfs_name_decode(const char *disk, char *out, size_t n);         /* 1 if an escaped name */
int vfs_hexdecode(const char *hex, char *out, size_t n);
int vfs_case_eq(const char *a, const char *b);

/* the metadata extended attribute of upper entries */
struct vfs_meta {
    int have;                       /* an attribute was found */
    uint32_t uid, gid, mode;        /* mode: permission bits incl. setuid/setgid/sticky */
    int have_origin;
    uint8_t origin_sha[32];
    char origin_path[VFS_PATH_MAX];
};
int vfs_meta_get(const char *hpath, struct vfs_meta *m);
int vfs_meta_set(const char *hpath, const struct vfs_meta *m);
/* xattrs available on the file system of a directory: 1 yes, 0 no */
int vfs_xattr_probe(const char *dir);
#endif
