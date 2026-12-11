/*
 * vfs_disk.c - on-disk names and metadata of the VFS.
 *
 * Names: a guest name N is stored as N, unless N starts with a reserved prefix (".wh.",
 * ".gvx~") or the directory already holds a different name equal to N ignoring case (on
 * a case-insensitive host); then it is stored as ".gvx~" + hex(N).
 *
 * Metadata: what the host file cannot hold (virtual owner, setuid/setgid/sticky, the
 * origin of a copy-up) is one extended attribute, user.gvx.meta (Linux) / gvx.meta
 * (macOS), text: "v1 u=<uid> g=<gid> m=<octal mode>[ o=<sha256 hex>][ p=<guest path>]".
 */
#include "vfs_internal.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/xattr.h>

#ifdef __APPLE__
#define META_NAME "gvx.meta"
static ssize_t xget(const char *p, const char *n, void *b, size_t l) { return getxattr(p, n, b, l, 0, XATTR_NOFOLLOW); }
static int xset(const char *p, const char *n, const void *b, size_t l) { return setxattr(p, n, b, l, 0, XATTR_NOFOLLOW); }
static int xdel(const char *p, const char *n) { return removexattr(p, n, XATTR_NOFOLLOW); }
#else
#define META_NAME "user.gvx.meta"
static ssize_t xget(const char *p, const char *n, void *b, size_t l) { return lgetxattr(p, n, b, l); }
static int xset(const char *p, const char *n, const void *b, size_t l) { return lsetxattr(p, n, b, l, 0); }
static int xdel(const char *p, const char *n) { return lremovexattr(p, n); }
#endif

int vfs_name_reserved(const char *name)
{
    return !strncmp(name, VFS_WH_PREFIX, 4) || !strncmp(name, VFS_ESC_PREFIX, 5);
}

void vfs_name_escape(const char *name, char *out, size_t n)
{
    static const char hx[] = "0123456789abcdef";
    size_t o = snprintf(out, n, "%s", VFS_ESC_PREFIX);
    for (const unsigned char *p = (const unsigned char *)name; *p && o + 2 < n; p++) {
        out[o++] = hx[*p >> 4];
        out[o++] = hx[*p & 15];
    }
    out[o < n ? o : n - 1] = 0;
}

int vfs_hexdecode(const char *hex, char *out, size_t n)
{
    size_t l = strlen(hex);
    if (!l || l % 2 || l / 2 >= n) return 0;
    for (size_t i = 0; i < l; i += 2) {
        int v = 0;
        for (int k = 0; k < 2; k++) {
            char c = hex[i + k];
            int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) return 0;
            v = v * 16 + d;
        }
        if (!v || v == '/') return 0;
        out[i / 2] = (char)v;
    }
    out[l / 2] = 0;
    return 1;
}

int vfs_name_decode(const char *disk, char *out, size_t n)
{
    if (strncmp(disk, VFS_ESC_PREFIX, 5)) return 0;
    return vfs_hexdecode(disk + 5, out, n);
}

int vfs_case_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
    }
    return !*a && !*b;
}

int vfs_meta_get(const char *hpath, struct vfs_meta *m)
{
    char b[VFS_PATH_MAX + 200];
    memset(m, 0, sizeof *m);
    ssize_t l = xget(hpath, META_NAME, b, sizeof b - 1);
    if (l <= 0) return 0;
    b[l] = 0;
    if (strncmp(b, "v1 ", 3)) return 0;
    m->have = 1;
    char *p = b + 3;
    while (*p) {
        while (*p == ' ') p++;
        if (!strncmp(p, "p=", 2)) { snprintf(m->origin_path, sizeof m->origin_path, "%s", p + 2); break; }
        char *e = p + strcspn(p, " ");
        char save = *e;
        *e = 0;
        if (!strncmp(p, "u=", 2)) m->uid = (uint32_t)strtoul(p + 2, NULL, 10);
        else if (!strncmp(p, "g=", 2)) m->gid = (uint32_t)strtoul(p + 2, NULL, 10);
        else if (!strncmp(p, "m=", 2)) m->mode = (uint32_t)strtoul(p + 2, NULL, 8);
        else if (!strncmp(p, "o=", 2) && strlen(p + 2) == 64) {
            int ok = 1;
            for (int i = 0; i < 32 && ok; i++) {
                unsigned v;
                if (sscanf(p + 2 + 2 * i, "%2x", &v) != 1) ok = 0;
                else m->origin_sha[i] = (uint8_t)v;
            }
            m->have_origin = ok;
        }
        *e = save;
        p = e;
    }
    return 1;
}

int vfs_meta_set(const char *hpath, const struct vfs_meta *m)
{
    char b[VFS_PATH_MAX + 200];
    int o = snprintf(b, sizeof b, "v1 u=%u g=%u m=%o", m->uid, m->gid, m->mode & 07777);
    if (m->have_origin) {
        char hx[65];
        vfs_sha256_hex(m->origin_sha, hx);
        o += snprintf(b + o, sizeof b - o, " o=%s", hx);
    }
    if (m->origin_path[0]) o += snprintf(b + o, sizeof b - o, " p=%s", m->origin_path);
    if (o >= (int)sizeof b) { errno = ENAMETOOLONG; return -1; }
    return xset(hpath, META_NAME, b, (size_t)o);
}

int vfs_xattr_probe(const char *dir)
{
    char p[VFS_PATH_MAX];
    snprintf(p, sizeof p, "%s/.gvx~xattr-probe.%d", dir, (int)getpid());
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return 0;
    close(fd);
    struct vfs_meta m = {.have = 1, .uid = 1, .gid = 2, .mode = 04755}, r;
    int ok = vfs_meta_set(p, &m) == 0 && vfs_meta_get(p, &r) && r.uid == 1 && r.gid == 2 && r.mode == 04755;
    xdel(p, META_NAME);
    unlink(p);
    return ok;
}
