/* layout.c - the install directory and the guest's mount table (see layout.h and the
 * reorganization plan, sections 3.1 and 4.2). */
#include "layout.h"
#include "vfs_internal.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef __APPLE__
const char *const gvx_layout_host_prefixes[] = {"/Users", "/Volumes", NULL};
#else
const char *const gvx_layout_host_prefixes[] = {"/home", "/mnt", "/media", "/run/media", NULL};
#endif

static int cat(char *out, size_t n, const char *a, const char *b)
{
    int r = snprintf(out, n, "%s%s%s", a, *b && b[0] != '/' ? "/" : "", b);
    if (r < 0 || (size_t)r >= n) { errno = ENAMETOOLONG; return -1; }
    return 0;
}

static int add(struct gvx_layout *L, const char *guest, enum vfs_mount_kind kind, const char *base, const char *rel)
{
    if (L->nmounts >= GVX_LAYOUT_MAXMOUNTS) { errno = ENOSPC; return -1; }
    int i = L->nmounts;
    if (snprintf(L->mbuf[i][0], VFS_PATH_MAX, "%s", guest) >= VFS_PATH_MAX) { errno = ENAMETOOLONG; return -1; }
    L->mounts[i].guest = L->mbuf[i][0];
    L->mounts[i].kind = kind;
    L->mounts[i].upper = NULL;
    if (base) {
        if (cat(L->mbuf[i][1], VFS_PATH_MAX, base, rel ? rel : "") < 0) return -1;
        L->mounts[i].upper = L->mbuf[i][1];
    }
    L->nmounts++;
    return 0;
}

/* a host passthrough prefix, unless one that is there already covers it */
static int add_host(struct gvx_layout *L, const char *p)
{
    char n[VFS_PATH_MAX];
    if (!p || p[0] != '/' || vfs_normalize(p, n, sizeof n) < 0 || !strcmp(n, "/")) return 0;
    for (int i = 0; i < L->nmounts; i++) {
        if (L->mounts[i].kind != VFS_HOST) continue;
        size_t l = strlen(L->mounts[i].guest);
        if (!strncmp(n, L->mounts[i].guest, l) && (n[l] == '/' || !n[l])) return 0;
    }
    return add(L, n, VFS_HOST, NULL, NULL);
}

int gvx_layout_init(struct gvx_layout *L, const char *home, const char *release_id, int sds, const char *host_home)
{
    memset(L, 0, sizeof *L);
    if (!home || home[0] != '/' || !release_id || !*release_id || strchr(release_id, '/') || strchr(release_id, ':')) {
        errno = EINVAL;
        return -1;
    }
    if (vfs_normalize(home, L->home, sizeof L->home) < 0) return -1;
    snprintf(L->release_id, sizeof L->release_id, "%s", release_id);
    L->sds = sds != 0;
    snprintf(L->host_home, sizeof L->host_home, "%s", host_home ? host_home : "");
    char rel[600];
    snprintf(rel, sizeof rel, "releases/%s", release_id);
    if (cat(L->release, sizeof L->release, L->home, rel) < 0 ||
        cat(L->index, sizeof L->index, L->release, sds ? "vfs-sds.idx" : "vfs-nosds.idx") < 0 ||
        cat(L->data, sizeof L->data, L->home, "data") < 0 || cat(L->run, sizeof L->run, L->home, "run") < 0 ||
        cat(L->logs, sizeof L->logs, L->home, "logs") < 0 || cat(L->gen, sizeof L->gen, L->run, "gen") < 0)
        return -1;
    /* the mount table of the plan's section 4.2 */
    if (add(L, "/", VFS_UNION, L->data, "root") < 0 ||
        add(L, "/opt/XSoft/GVX/system/ns", VFS_PLAIN, L->data, "ns") < 0 ||
        add(L, "/opt/XSoft/GVX/desktops", VFS_PLAIN, L->data, "desktops") < 0 ||
        add(L, "/opt/XSoft/GVX/system/printing", VFS_PLAIN, L->data, "printing") < 0 ||
        add(L, "/opt/XSoft/SDS", VFS_UNION, L->data, "sds") < 0 ||
        add(L, "/opt/XSoft/License/license.dat", VFS_FILE, L->data, "license.dat") < 0 ||
        add(L, "/opt/XSoft/logs", VFS_PLAIN, L->logs, "") < 0 ||
        add(L, "/opt/XSoft/GVX/misc", VFS_VOLATILE, L->run, "misc") < 0 ||
        add(L, GVX_GUEST_TMP, VFS_PLAIN, L->run, "tmp") < 0 ||
        add(L, "/var/tmp", VFS_PLAIN, L->run, "tmp") < 0 ||
        add_host(L, GVX_HOST_X11_DIR) < 0 ||     /* (X servers: the host's) */
        add(L, "/dev", VFS_DEV, NULL, NULL) < 0 ||
        add(L, "/proc", VFS_HOST, NULL, NULL) < 0)
        return -1;
    for (int i = 0; gvx_layout_host_prefixes[i]; i++)
        if (add_host(L, gvx_layout_host_prefixes[i]) < 0) return -1;
    if (*L->host_home && add_host(L, L->host_home) < 0) return -1;
    L->casefold = VFS_CASEFOLD_AUTO;
    L->first_extra = L->nmounts;
    return 0;
}

int gvx_layout_add_host(struct gvx_layout *L, const char *path)
{
    if (!path || path[0] != '/') { errno = EINVAL; return -1; }
    return add_host(L, path);
}

int gvx_layout_from_env(struct gvx_layout *L)
{
    const char *home = getenv("GVX_HOME"), *s = getenv("GVX_SESSION");
    if (!home || !*home || !s || !*s) return 0;
    const char *c1 = strchr(s, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
    if (!c1 || !c2 || c1 == s || (size_t)(c1 - s) >= 256) { errno = EINVAL; return -1; }
    char id[256], var[32];
    snprintf(id, sizeof id, "%.*s", (int)(c1 - s), s);
    if ((size_t)(c2 - c1 - 1) >= sizeof var) { errno = EINVAL; return -1; }
    snprintf(var, sizeof var, "%.*s", (int)(c2 - c1 - 1), c1 + 1);
    int sds, cf = VFS_CASEFOLD_AUTO;
    char *slash = strchr(var, '/');
    if (slash) {
        *slash++ = 0;
        if (!strcmp(slash, "on")) cf = VFS_CASEFOLD_ON;
        else if (!strcmp(slash, "off")) cf = VFS_CASEFOLD_OFF;
        else { errno = EINVAL; return -1; }
    }
    if (!strcmp(var, "sds")) sds = 1;
    else if (!strcmp(var, "nosds")) sds = 0;
    else { errno = EINVAL; return -1; }
    /* the home directory, then the further host directories, one per line */
    char hh[VFS_PATH_MAX];
    const char *rest = c2 + 1, *nl = strchr(rest, '\n');
    size_t hl = nl ? (size_t)(nl - rest) : strlen(rest);
    if (hl >= sizeof hh) { errno = ENAMETOOLONG; return -1; }
    snprintf(hh, sizeof hh, "%.*s", (int)hl, rest);
    if (gvx_layout_init(L, home, id, sds, hh) < 0) return -1;
    L->casefold = cf;
    while (nl) {
        rest = nl + 1;
        nl = strchr(rest, '\n');
        size_t l = nl ? (size_t)(nl - rest) : strlen(rest);
        if (l >= sizeof hh) { errno = ENAMETOOLONG; return -1; }
        snprintf(hh, sizeof hh, "%.*s", (int)l, rest);
        if (gvx_layout_add_host(L, hh) < 0) return -1;
    }
    return 1;
}

const char *gvx_layout_session(const struct gvx_layout *L, char *buf, size_t n)
{
    size_t o = (size_t)snprintf(buf, n, "%s:%s%s:%s", L->release_id, L->sds ? "sds" : "nosds",
                                L->casefold == VFS_CASEFOLD_ON ? "/on" : L->casefold == VFS_CASEFOLD_OFF ? "/off" : "",
                                L->host_home);
    for (int i = L->first_extra; i < L->nmounts && o < n; i++)
        o += (size_t)snprintf(buf + o, n - o, "\n%s", L->mounts[i].guest);
    return buf;
}

const char *gvx_layout_path(const struct gvx_layout *L, const char *base, const char *rel, char *buf, size_t n)
{
    (void)L;
    if (cat(buf, n, base, rel ? rel : "") < 0) buf[0] = 0;
    return buf;
}

struct vfs *gvx_layout_vfs(const struct gvx_layout *L, uint32_t uid, uint32_t gid)
{
    struct stat st;
    struct vfs_params p = {
        .index = L->index, .release = L->release,
        .gen = stat(L->gen, &st) == 0 && S_ISDIR(st.st_mode) ? L->gen : NULL,
        .mounts = L->mounts, .nmounts = L->nmounts,
        .casefold = L->casefold, .uid = uid, .gid = gid,
    };
    return vfs_new(&p);
}

/* is host below dir: the rest (after the slash, "" for dir itself), or NULL */
static const char *below(const char *host, const char *dir)
{
    size_t l = strlen(dir);
    if (!l || strncmp(host, dir, l) || (host[l] && host[l] != '/')) return NULL;
    return host[l] ? host + l + 1 : host + l;
}

int gvx_layout_guest_of_host(const struct gvx_layout *L, const char *host, char *out, size_t n)
{
    char best[VFS_PATH_MAX] = "", lay[VFS_PATH_MAX];
    size_t bestlen = 0;
    const char *guest_at = NULL, *rest = NULL;
    /* the release's layers and the generated files: the guest's root */
    static const char *const layers[] = {"root", "variants/sds", "port-root", NULL};
    for (int i = 0; layers[i]; i++) {
        if (snprintf(lay, sizeof lay, "%s/%s", L->release, layers[i]) >= (int)sizeof lay) continue;
        const char *r = below(host, lay);
        if (r && strlen(lay) > bestlen) {
            if (i == 2 && !strncmp(r, VFS_NATIVE_DIR, strlen(VFS_NATIVE_DIR))) continue;
            bestlen = strlen(lay); guest_at = "/"; rest = r;
        }
    }
    const char *r = below(host, L->gen);
    if (r && strlen(L->gen) > bestlen) { bestlen = strlen(L->gen); guest_at = "/"; rest = r; }
    /* the mounts' upper directories (host mounts: the same path) */
    for (int i = 0; i < L->nmounts; i++) {
        const struct vfs_mount *m = &L->mounts[i];
        if (m->kind == VFS_DEV || m->kind == VFS_FILE) continue;
        const char *dir = m->kind == VFS_HOST ? m->guest : m->upper;
        if (!dir || !(r = below(host, dir)) || strlen(dir) <= bestlen) continue;   /* (the first of equals: /tmp) */
        bestlen = strlen(dir); guest_at = m->guest; rest = r;
    }
    if (!guest_at) { errno = ENOENT; return -1; }
    /* the rest, component by component, with escaped names decoded */
    snprintf(best, sizeof best, "%s", strcmp(guest_at, "/") ? guest_at : "");
    char comp[VFS_PATH_MAX], name[VFS_PATH_MAX];
    while (*rest) {
        const char *e = strchr(rest, '/');
        size_t cl = e ? (size_t)(e - rest) : strlen(rest);
        snprintf(comp, sizeof comp, "%.*s", (int)cl, rest);
        if (!vfs_name_decode(comp, name, sizeof name)) snprintf(name, sizeof name, "%s", comp);
        size_t bl = strlen(best);
        if (snprintf(best + bl, sizeof best - bl, "/%s", name) >= (int)(sizeof best - bl)) { errno = ENAMETOOLONG; return -1; }
        rest = e ? e + 1 : rest + cl;
    }
    if (!*best) snprintf(best, sizeof best, "/");
    if (snprintf(out, n, "%s", best) >= (int)n) { errno = ENAMETOOLONG; return -1; }
    return 0;
}

static int mkdirs(const char *p, mode_t mode)
{
    char d[VFS_PATH_MAX];
    snprintf(d, sizeof d, "%s/", p);
    for (char *s = d + 1; *s; s++) {
        if (*s != '/') continue;
        *s = 0;
        if (mkdir(d, mode) < 0 && errno != EEXIST) return -1;
        *s = '/';
    }
    return 0;
}

int gvx_layout_mkdirs(const struct gvx_layout *L)
{
    /* (not ns: GlobalView makes its system volume at the first start, when there is none;
       an empty one is a damaged volume to it) */
    static const char *const data[] = {"root", "desktops", "printing", "sds", "port-services", NULL};
    static const char *const run[] = {"tmp", "misc", "gen", "pids", "locks", "shm", NULL};
    char p[VFS_PATH_MAX];
    for (int i = 0; data[i]; i++)
        if (mkdirs(gvx_layout_path(L, L->data, data[i], p, sizeof p), 0755) < 0) return -1;
    for (int i = 0; run[i]; i++)
        if (mkdirs(gvx_layout_path(L, L->run, run[i], p, sizeof p), 0755) < 0) return -1;
    if (mkdirs(L->logs, 0755) < 0) return -1;
    /* the guest's /tmp: world-writable and sticky, as Solaris' (startgvx checks) */
    chmod(gvx_layout_path(L, L->run, "tmp", p, sizeof p), 01777);
    return 0;
}
