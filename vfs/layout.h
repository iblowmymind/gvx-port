/*
 * layout.h - the install directory of gvx-port and the guest's mount table.
 *
 *   <home>/releases/<id>/        a release: root/, variants/sds/, port-root/, port-services/,
 *                                native-cache/, vfs-sds.idx, vfs-nosds.idx, manifest.json
 *   <home>/releases/current      -> <id>
 *   <home>/data/                 what the guest keeps (root, ns, desktops, printing, sds, ...)
 *   <home>/run/                  what dies with the session (tmp, misc, gen, pids, locks, shm)
 *   <home>/logs/                 /opt/XSoft/logs and the port's own logs
 *
 * A session is named by the environment of every process that belongs to it:
 *   GVX_HOME     the install directory
 *   GVX_SESSION  "<release id>:<sds|nosds>[/<casefold on|off>]:<host home directory>"
 *                followed by "\n<host directory>" for each further host passthrough
 *                (config/gvx-port.toml's [vfs]; set by gvxctl)
 * The same layout gives every program of the session (the runtime, gvsh,
 * gvxctl) the same view of the file system.
 */
#ifndef GVX_LAYOUT_H
#define GVX_LAYOUT_H
#include "vfs.h"

#define GVX_LAYOUT_MAXMOUNTS 32

struct gvx_layout {
    char home[VFS_PATH_MAX];        /* install directory */
    char release_id[256];
    int sds;
    char host_home[VFS_PATH_MAX];   /* the user's real home directory (host passthrough) */
    int casefold;                   /* VFS_CASEFOLD_* of the view */
    int first_extra;                /* mounts[first_extra..]: gvx_layout_add_host's */
    char release[VFS_PATH_MAX];     /* <home>/releases/<id> */
    char index[VFS_PATH_MAX];       /* <release>/vfs-<variant>.idx */
    char data[VFS_PATH_MAX], run[VFS_PATH_MAX], logs[VFS_PATH_MAX], gen[VFS_PATH_MAX];
    struct vfs_mount mounts[GVX_LAYOUT_MAXMOUNTS];
    char mbuf[GVX_LAYOUT_MAXMOUNTS][2][VFS_PATH_MAX];
    int nmounts;
};

/* Fill L for install directory HOME, release ID and variant; host_home may be NULL or ""
   (no home directory passthrough).  Returns 0, or -1 with errno (ENAMETOOLONG, EINVAL). */
/* Paths of the mount table outside the install.  The guest's /tmp is run/tmp; the host's X
   socket directory is passed through to the guest, and x8proxy (and Xlib) find the X
   servers' sockets and lock files there. */
#define GVX_GUEST_TMP "/tmp"
#define GVX_HOST_X11_DIR "/tmp/.X11-unix"
#define GVX_HOST_X11_LOCK "/tmp/.X%d-lock"

int gvx_layout_init(struct gvx_layout *L, const char *home, const char *release_id, int sds, const char *host_home);
/* one more host directory the guest sees as itself (an absolute path; one below a host
   passthrough already there adds nothing).  0, or -1 (ENOSPC, ENAMETOOLONG, EINVAL) */
int gvx_layout_add_host(struct gvx_layout *L, const char *path);
/* From the environment (GVX_HOME, GVX_SESSION): 1 = a session, 0 = none, -1 = malformed */
int gvx_layout_from_env(struct gvx_layout *L);
/* the GVX_SESSION value for L (into buf) */
const char *gvx_layout_session(const struct gvx_layout *L, char *buf, size_t n);
/* a path below the install directory, run/, data/, the release ... (into buf) */
const char *gvx_layout_path(const struct gvx_layout *L, const char *base, const char *rel, char *buf, size_t n);
/* the view of the file system for a session (virtual owner of upper files without
   metadata: uid/gid) */
struct vfs *gvx_layout_vfs(const struct gvx_layout *L, uint32_t uid, uint32_t gid);
/* the guest path of a host path of the view (a release layer, an upper directory, a
   host passthrough): 0, or -1 (ENOENT: not one; ENAMETOOLONG) */
int gvx_layout_guest_of_host(const struct gvx_layout *L, const char *host, char *out, size_t n);
/* create the writable directories of the install (data/..., run/..., logs) */
int gvx_layout_mkdirs(const struct gvx_layout *L);

/* the host passthrough prefixes of this platform (NULL-terminated) */
extern const char *const gvx_layout_host_prefixes[];
#endif
