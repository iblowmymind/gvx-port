/*
 * vfs.c - path resolution and operations of libgvxvfs (see vfs.h and the reorganization
 * plan, section 4).
 *
 * Resolution walks a path component by component from the root (or the virtual working
 * directory), following symbolic links itself (guest links may be absolute), and keeps
 * the state of the directory it is in: the mount, the directory's place in the upper (if
 * it is there), whether the lowers still apply below it, the index entry and the
 * generated-layer directory.  Per component in a union mount: an upper entry wins (unless
 * it is a stale shadow); else a whiteout hides the lowers; else the generated layer; else
 * the index.
 *
 * Crash and race consistency, by ordering:
 *   create      create the upper entry, then remove a whiteout of the name (an upper entry
 *               wins over a whiteout, so both existing for a moment is harmless);
 *   copy-up     to a hidden temporary in the target directory, metadata set, then link()
 *               into place (a racing copy-up wins harmlessly);
 *   unlink      whiteout first, then the upper entry;
 *   mkdir over  a whiteout: made under a temporary name with its opaque marker, then
 *               renamed into place;
 *   rename      whiteout of the source first, then rename() in the upper, then the
 *               whiteout at the destination is removed.
 */
#include "vfs_internal.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/time.h>
#ifdef __APPLE__
#include <sys/attr.h>
#endif

#define PMAX VFS_PATH_MAX

enum { CF_OFF, CF_EMULATE, CF_NATIVE };
enum { SRC_NONE, SRC_UPPER, SRC_GEN, SRC_INDEX, SRC_HOST, SRC_SYNTH, SRC_DEV };

struct mnt { char *guest; size_t glen; int kind; char *upper; };

struct vfs {
    struct vfs_idx *ix;
    char **layerdir;
    char *gen;
    struct mnt *m;
    int nm, root_mount;
    int cf;
    uint32_t uid, gid, cuid, cgid;
    char cwd[PMAX];
    void (*trace)(const char *);
    unsigned seq;
};

/* the state of a directory reached by a walk */
struct dst {
    char guest[PMAX];
    int mi;
    char up[PMAX];          /* union: the directory in the upper (when up_ok) */
    int up_ok;
    int lowers;             /* union: lowers apply to its children */
    const struct vfs_ientry *ie;
    char gen[PMAX];
    int gen_ok;
    char host[PMAX];        /* plain/file/host: the host directory */
    int synth;
};

/* one directory entry */
struct ent {
    char guest[PMAX];
    char name[256];
    int mi, kind;           /* the mount the entry belongs to (a mount root: that mount) */
    int exists, src, mountroot;
    char type;              /* f d l, or o (other: socket, fifo, device) */
    char host[PMAX];        /* the existing file */
    char updisk[600];       /* union: its on-disk name in the parent's upper */
    const struct vfs_ientry *ie;   /* visible index entry */
    const struct vfs_ientry *il;   /* index entry at the path (visible or not) */
    int gen_has;            /* the generated layer has the name */
    int whiteout;           /* a valid whiteout hides the lowers */
    char whdisk[600];
    char staledisk[600];    /* union: an ignored stale shadow's on-disk name in the parent's upper */
    int pinned;
};

/* ------------------------------------------------------------------ small helpers */
static void tr(struct vfs *v, const char *op, const char *guest, const char *what, const char *host)
{
    if (!v->trace) return;
    char line[3 * PMAX];
    snprintf(line, sizeof line, "%s %s -> %s %s", op, guest, what, host ? host : "");
    v->trace(line);
}

static void join(char *out, size_t n, const char *a, const char *b)
{
    size_t al = strlen(a);
    if (al && a[al - 1] == '/') snprintf(out, n, "%s%s", a, b);
    else snprintf(out, n, "%s/%s", a, b);
}

static char tchar(mode_t m)
{
    return S_ISDIR(m) ? VFS_T_DIR : S_ISLNK(m) ? VFS_T_LINK : S_ISREG(m) ? VFS_T_FILE : 'o';
}

int vfs_normalize(const char *in, char *out, size_t n)
{
    char buf[PMAX];
    size_t o = 0;
    buf[0] = 0;
    for (const char *p = in; *p;) {
        while (*p == '/') p++;
        if (!*p) break;
        size_t l = strcspn(p, "/");
        if (l == 1 && p[0] == '.') { p += l; continue; }
        if (l == 2 && p[0] == '.' && p[1] == '.') {
            while (o > 0 && buf[o - 1] != '/') o--;
            if (o > 0) o--;
            buf[o] = 0;
            p += l;
            continue;
        }
        if (o + 1 + l + 1 > sizeof buf) { errno = ENAMETOOLONG; return -1; }
        buf[o++] = '/';
        memcpy(buf + o, p, l);
        o += l;
        buf[o] = 0;
        p += l;
    }
    if (!o) { buf[0] = '/'; buf[1] = 0; }
    if (strlen(buf) + 1 > n) { errno = ENAMETOOLONG; return -1; }
    snprintf(out, n, "%s", buf);
    return 0;
}

static int mount_exact(struct vfs *v, const char *g)
{
    for (int i = 0; i < v->nm; i++) if (!strcmp(v->m[i].guest, g)) return i;
    return -1;
}

/* a strict prefix of a mount point: shown as a directory if nothing else is there */
static int mount_prefix(struct vfs *v, const char *g)
{
    size_t l = strlen(g);
    for (int i = 0; i < v->nm; i++) {
        const char *m = v->m[i].guest;
        if (!strcmp(g, "/")) { if (strcmp(m, "/")) return 1; continue; }
        if (strlen(m) > l && !strncmp(m, g, l) && m[l] == '/') return 1;
    }
    return 0;
}

static int is_union(int kind) { return kind == VFS_UNION || kind == VFS_VOLATILE; }

/* ------------------------------------------------------------------ on-disk names */
static int name_listed(const char *dir, const char *name)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *de;
    int hit = 0;
    while (!hit && (de = readdir(d))) hit = !strcmp(de->d_name, name);
    closedir(d);
    return hit;
}

static int truename_is(struct vfs *v, const char *dir, const char *name)
{
    if (v->cf == CF_EMULATE) return name_listed(dir, name);
#ifdef __APPLE__
    if (v->cf == CF_NATIVE) {
        char p[PMAX];
        join(p, sizeof p, dir, name);
        struct attrlist al = {.bitmapcount = ATTR_BIT_MAP_COUNT, .commonattr = ATTR_CMN_NAME};
        struct { uint32_t len; attrreference_t ref; char buf[1024]; } __attribute__((packed)) r;
        if (getattrlist(p, &al, &r, sizeof r, FSOPT_NOFOLLOW) < 0) return 0;
        if (!strcmp((char *)&r.ref + r.ref.attr_dataoffset, name)) return 1;
        /* (of a file with several hard links this can be another link's name: the
           directory says which names it has) */
        return name_listed(dir, name);
    }
#endif
    (void)dir; (void)name;
    return 1;
}

/* a different name equal to NAME ignoring case exists in DIR */
static int case_collision(struct vfs *v, const char *dir, const char *name)
{
    if (v->cf == CF_OFF) return 0;
    if (v->cf == CF_EMULATE) {
        DIR *d = opendir(dir);
        if (!d) return 0;
        struct dirent *de;
        int hit = 0;
        while (!hit && (de = readdir(d))) hit = strcmp(de->d_name, name) && vfs_case_eq(de->d_name, name);
        closedir(d);
        return hit;
    }
    char p[PMAX];
    struct stat st;
    join(p, sizeof p, dir, name);
    return lstat(p, &st) == 0 && !truename_is(v, dir, name);
}

/* find guest NAME in upper directory DIR: 1 and its disk name, or 0 */
static int disk_find(struct vfs *v, const char *dir, const char *name, char *disk, size_t dn, struct stat *st)
{
    char p[PMAX], esc[600];
    if (!vfs_name_reserved(name)) {
        join(p, sizeof p, dir, name);
        if (lstat(p, st) == 0 && (v->cf == CF_OFF || truename_is(v, dir, name))) {
            snprintf(disk, dn, "%s", name);
            return 1;
        }
        if (v->cf == CF_OFF) return 0;
    }
    vfs_name_escape(name, esc, sizeof esc);
    join(p, sizeof p, dir, esc);
    if (lstat(p, st) == 0) { snprintf(disk, dn, "%s", esc); return 1; }
    return 0;
}

static void disk_new(struct vfs *v, const char *dir, const char *name, char *disk, size_t dn)
{
    if (vfs_name_reserved(name) || case_collision(v, dir, name)) vfs_name_escape(name, disk, dn);
    else snprintf(disk, dn, "%s", name);
}

static void wh_escaped(const char *name, char *out, size_t n)
{
    char esc[600];
    vfs_name_escape(name, esc, sizeof esc);
    snprintf(out, n, VFS_WH_PREFIX "~%s", esc + 5);
}
static int wh_must_escape(const char *name) { return name[0] == '~' || vfs_case_eq(name, ".opq"); }

static int wh_find(struct vfs *v, const char *dir, const char *name, char *disk, size_t dn)
{
    char p[PMAX], w[600];
    struct stat st;
    if (!wh_must_escape(name)) {
        snprintf(w, sizeof w, VFS_WH_PREFIX "%s", name);
        join(p, sizeof p, dir, w);
        if (lstat(p, &st) == 0 && (v->cf == CF_OFF || truename_is(v, dir, w))) { snprintf(disk, dn, "%s", w); return 1; }
    }
    wh_escaped(name, w, sizeof w);
    join(p, sizeof p, dir, w);
    if (lstat(p, &st) == 0) { snprintf(disk, dn, "%s", w); return 1; }
    return 0;
}

static void wh_new(struct vfs *v, const char *dir, const char *name, char *disk, size_t dn)
{
    char w[600];
    snprintf(w, sizeof w, VFS_WH_PREFIX "%s", name);
    if (wh_must_escape(name) || case_collision(v, dir, w)) wh_escaped(name, disk, dn);
    else snprintf(disk, dn, "%s", w);
}

/* the guest name of an on-disk name of an upper directory (0: hidden) */
static int disk_guest_name(const char *disk, char *out, size_t n)
{
    if (vfs_name_decode(disk, out, n)) return 1;
    if (vfs_name_reserved(disk)) return 0;
    snprintf(out, n, "%s", disk);
    return 1;
}
/* the guest name a whiteout file hides (0: not a whiteout) */
static int wh_guest_name(const char *disk, char *out, size_t n)
{
    if (strncmp(disk, VFS_WH_PREFIX, 4) || !strcmp(disk, VFS_OPAQUE)) return 0;
    if (disk[4] == '~') return vfs_hexdecode(disk + 5, out, n);
    snprintf(out, n, "%s", disk + 4);
    return 1;
}

static int is_opaque(const char *updir)
{
    char p[PMAX];
    struct stat st;
    join(p, sizeof p, updir, VFS_OPAQUE);
    return lstat(p, &st) == 0;
}

/* ------------------------------------------------------------------ index helpers */
static void layer_path(struct vfs *v, const struct vfs_ientry *e, const char *guest, char *out, size_t n)
{
    const char *disk = e->disk ? vfs_idx_str(v->ix, e->disk) : guest + 1;
    if (!*disk) snprintf(out, n, "%s", v->layerdir[e->layer]);
    else join(out, n, v->layerdir[e->layer], disk);
}

/* an upper entry or whiteout with this metadata is a stale shadow of index entry il */
static int stale(const struct vfs_ientry *il, const char *hpath)
{
    if (!il || il->klass != VFS_C_PROGRAM || il->type != VFS_T_FILE) return 0;
    struct vfs_meta m;
    if (!vfs_meta_get(hpath, &m) || !m.have_origin) return 0;
    return memcmp(m.origin_sha, il->sha256, 32) != 0;
}

/* ------------------------------------------------------------------ setup */
struct vfs *vfs_new(const struct vfs_params *p)
{
    struct vfs *v = calloc(1, sizeof *v);
    if (p->index) {
        if (!(v->ix = vfs_idx_open(p->index))) { free(v); return NULL; }
        uint32_t nl = vfs_idx_nlayers(v->ix);
        v->layerdir = calloc(nl ? nl : 1, sizeof *v->layerdir);
        for (uint32_t i = 0; i < nl; i++) {
            char d[PMAX];
            join(d, sizeof d, p->release ? p->release : ".", vfs_idx_layer(v->ix, i));
            v->layerdir[i] = strdup(d);
        }
    }
    v->gen = p->gen ? strdup(p->gen) : NULL;
    v->m = calloc(p->nmounts, sizeof *v->m);
    v->root_mount = -1;
    for (int i = 0; i < p->nmounts; i++) {
        char g[PMAX];
        if (vfs_normalize(p->mounts[i].guest, g, sizeof g) < 0) { vfs_free(v); return NULL; }
        v->m[v->nm].guest = strdup(g);
        v->m[v->nm].glen = strlen(g);
        v->m[v->nm].kind = p->mounts[i].kind;
        v->m[v->nm].upper = p->mounts[i].upper ? strdup(p->mounts[i].upper) : strdup(g);
        if (!strcmp(g, "/")) v->root_mount = v->nm;
        v->nm++;
    }
    if (v->root_mount < 0 || !is_union(v->m[v->root_mount].kind)) { vfs_free(v); errno = EINVAL; return NULL; }
    v->uid = v->cuid = p->uid;
    v->gid = v->cgid = p->gid;
    strcpy(v->cwd, "/");
    v->cf = CF_OFF;
#ifdef __APPLE__
    {
        /* a case-insensitive volume always needs the escaping, whatever was asked: "off"
           cannot be honored there */
        long cs = pathconf(v->m[v->root_mount].upper, _PC_CASE_SENSITIVE);
        v->cf = cs == 0 ? CF_NATIVE : p->casefold == VFS_CASEFOLD_ON ? CF_EMULATE : CF_OFF;
    }
#else
    if (p->casefold == VFS_CASEFOLD_ON) v->cf = CF_EMULATE;
#endif
    return v;
}

void vfs_free(struct vfs *v)
{
    if (!v) return;
    if (v->ix) {
        for (uint32_t i = 0; i < vfs_idx_nlayers(v->ix); i++) free(v->layerdir[i]);
        vfs_idx_close(v->ix);
    }
    free(v->layerdir);
    for (int i = 0; i < v->nm; i++) { free(v->m[i].guest); free(v->m[i].upper); }
    free(v->m);
    free(v->gen);
    free(v);
}

void vfs_set_creds(struct vfs *v, uint32_t uid, uint32_t gid) { v->cuid = uid; v->cgid = gid; }
int vfs_casefold_active(const struct vfs *v) { return v->cf != CF_OFF; }
struct vfs_idx *vfs_index(const struct vfs *v) { return v->ix; }

int vfs_idx_host(struct vfs *v, const struct vfs_ientry *e, char *out, size_t n)
{
    char g[PMAX];
    if (!v->ix || !e || !vfs_idx_path(v->ix, e, g, sizeof g)) return -1;
    layer_path(v, e, g, out, n);
    return 0;
}
void vfs_set_trace(struct vfs *v, void (*fn)(const char *)) { v->trace = fn; }

/* ------------------------------------------------------------------ directory states */
static void dst_mountroot(struct vfs *v, int mi, const char *guest, struct dst *d)
{
    memset(d, 0, sizeof *d);
    snprintf(d->guest, sizeof d->guest, "%s", guest);
    d->mi = mi;
    struct mnt *m = &v->m[mi];
    struct stat st;
    if (is_union(m->kind)) {
        snprintf(d->up, sizeof d->up, "%s", m->upper);
        d->up_ok = stat(m->upper, &st) == 0 && S_ISDIR(st.st_mode);
        d->lowers = !(d->up_ok && is_opaque(d->up));
        d->ie = v->ix ? vfs_idx_lookup(v->ix, guest) : NULL;
        if (d->ie && d->ie->type != VFS_T_DIR) d->ie = NULL;
        if (v->gen) {
            if (strcmp(guest, "/")) join(d->gen, sizeof d->gen, v->gen, guest + 1);
            else snprintf(d->gen, sizeof d->gen, "%s", v->gen);
            d->gen_ok = stat(d->gen, &st) == 0 && S_ISDIR(st.st_mode);
        }
    } else {
        snprintf(d->host, sizeof d->host, "%s", m->upper);
    }
}

static void ent_lookup(struct vfs *v, const struct dst *d, const char *name, struct ent *e)
{
    memset(e, 0, sizeof *e);
    snprintf(e->name, sizeof e->name, "%s", name);
    join(e->guest, sizeof e->guest, d->guest, name);
    struct stat st;
    int mi = mount_exact(v, e->guest);
    if (mi >= 0 && mi != d->mi) {
        struct mnt *m = &v->m[mi];
        e->mi = mi;
        e->kind = m->kind;
        e->mountroot = 1;
        e->il = v->ix ? vfs_idx_lookup(v->ix, e->guest) : NULL;
        if (m->kind == VFS_DEV) { e->exists = 1; e->type = VFS_T_DIR; e->src = SRC_DEV; snprintf(e->host, sizeof e->host, "%s", e->guest); return; }
        snprintf(e->host, sizeof e->host, "%s", m->upper);
        if (lstat(m->upper, &st) == 0) { e->exists = 1; e->type = tchar(st.st_mode); e->src = is_union(m->kind) ? SRC_UPPER : SRC_HOST; }
        else if (is_union(m->kind)) { e->exists = 1; e->type = VFS_T_DIR; e->src = SRC_SYNTH; }
        return;
    }
    e->mi = d->mi;
    e->kind = v->m[d->mi].kind;
    if (d->synth && !is_union(e->kind)) e->kind = VFS_UNION;
    if (e->kind == VFS_DEV) {
        e->exists = 1; e->src = SRC_DEV; e->type = 'o';
        snprintf(e->host, sizeof e->host, "%s", e->guest);
        /* the host's device directories (/dev/pts of a terminal's name, /dev/fd) */
        if (stat(e->host, &st) == 0 && S_ISDIR(st.st_mode)) e->type = VFS_T_DIR;
        return;
    }
    if (!is_union(e->kind) && !d->synth) {
        join(e->host, sizeof e->host, d->host, name);
        if (lstat(e->host, &st) == 0) { e->exists = 1; e->type = tchar(st.st_mode); e->src = SRC_HOST; }
        return;
    }
    /* union */
    const struct vfs_ientry *il = d->lowers && d->ie ? vfs_idx_child(v->ix, d->ie, name) : NULL;
    if (!d->lowers && d->ie && v->ix) il = NULL;
    e->il = d->ie ? vfs_idx_child(v->ix, d->ie, name) : NULL;
    if (d->up_ok && disk_find(v, d->up, name, e->updisk, sizeof e->updisk, &st)) {
        join(e->host, sizeof e->host, d->up, e->updisk);
        if (!stale(e->il, e->host)) {
            e->exists = 1;
            e->src = SRC_UPPER;
            e->type = tchar(st.st_mode);
        } else {
            snprintf(e->staledisk, sizeof e->staledisk, "%s", e->updisk);
            e->updisk[0] = 0;    /* ignored: the release's newer file shows */
            tr(v, "stale", e->guest, "upper", e->host);
        }
    }
    if (d->lowers && d->up_ok && wh_find(v, d->up, name, e->whdisk, sizeof e->whdisk)) {
        char wp[PMAX];
        join(wp, sizeof wp, d->up, e->whdisk);
        if (stale(e->il, wp)) { tr(v, "stale", e->guest, "whiteout", wp); }
        else e->whiteout = 1;
    }
    char gp[PMAX];
    if (d->lowers && d->gen_ok) {
        join(gp, sizeof gp, d->gen, name);
        struct stat gs;
        if (lstat(gp, &gs) == 0) {
            e->gen_has = 1;
            if (!e->exists && !e->whiteout) {
                e->exists = 1; e->src = SRC_GEN; e->type = tchar(gs.st_mode);
                snprintf(e->host, sizeof e->host, "%s", gp);
            }
        }
    }
    if (il && !e->whiteout) {
        e->ie = il;
        if (!e->exists) {
            e->exists = 1; e->src = SRC_INDEX; e->type = il->type;
            layer_path(v, il, e->guest, e->host, sizeof e->host);
        }
    }
    if (e->il && (e->il->flags & VFS_F_PINNED)) {
        e->pinned = 1;
        if (e->exists && e->src == SRC_UPPER) { /* a pinned path is always the release's */ }
        e->exists = 1; e->src = SRC_INDEX; e->type = e->il->type; e->ie = e->il;
        layer_path(v, e->il, e->guest, e->host, sizeof e->host);
    }
    if (!e->exists && mount_prefix(v, e->guest)) { e->exists = 1; e->src = SRC_SYNTH; e->type = VFS_T_DIR; }
}

static void dst_descend(struct vfs *v, const struct dst *d, const struct ent *e, struct dst *c)
{
    if (e->mountroot) { dst_mountroot(v, e->mi, e->guest, c); return; }
    memset(c, 0, sizeof *c);
    snprintf(c->guest, sizeof c->guest, "%s", e->guest);
    c->mi = d->mi;
    if (e->src == SRC_SYNTH) { c->synth = 1; c->lowers = 0; return; }
    if (!is_union(v->m[d->mi].kind) && !d->synth) {
        snprintf(c->host, sizeof c->host, "%s", e->host);
        return;
    }
    if (d->synth) {   /* a synthesized directory of the root union has nothing below it */
        c->lowers = 0;
        return;
    }
    if (e->src == SRC_UPPER) {
        snprintf(c->up, sizeof c->up, "%s", e->host);
        c->up_ok = 1;
    }
    int lower_dir = (e->il && e->il->type == VFS_T_DIR) || e->gen_has;
    c->lowers = d->lowers && !e->whiteout && lower_dir && !(c->up_ok && is_opaque(c->up));
    if (c->lowers) {
        c->ie = e->il && e->il->type == VFS_T_DIR ? e->il : NULL;
        if (d->gen_ok) {
            struct stat st;
            join(c->gen, sizeof c->gen, d->gen, e->name);
            c->gen_ok = stat(c->gen, &st) == 0 && S_ISDIR(st.st_mode);
        }
    }
}

/* ------------------------------------------------------------------ the walk */
struct walk {
    struct dst parent;      /* the directory the final component is in */
    struct ent e;           /* the final component */
    int is_root;
};

static int readlink_ent(struct vfs *v, const struct ent *e, char *buf, size_t n)
{
    if (e->src == SRC_INDEX) { snprintf(buf, n, "%s", vfs_idx_str(v->ix, e->ie->link)); return 0; }
    ssize_t l = readlink(e->host, buf, n - 1);
    if (l < 0) return -1;
    buf[l] = 0;
    return 0;
}

static int walk(struct vfs *v, const char *path, int follow, struct walk *w, int depth);

/* the state of directory GUEST (canonical) */
static int walk_dir(struct vfs *v, const char *guest, struct dst *out, int depth)
{
    if (!strcmp(guest, "/")) { dst_mountroot(v, v->root_mount, "/", out); return 0; }
    struct walk *w = malloc(sizeof *w);
    int r = walk(v, guest, 1, w, depth + 1);
    if (r == 0 && !w->e.exists) { errno = ENOENT; r = -1; }
    if (r == 0 && w->e.type != VFS_T_DIR) { errno = ENOTDIR; r = -1; }
    if (r == 0) {
        if (w->is_root) dst_mountroot(v, v->root_mount, "/", out);
        else dst_descend(v, &w->parent, &w->e, out);
    }
    free(w);
    return r;
}

/* w becomes "directory D itself": its parent's state and its entry there */
static int self_entry(struct vfs *v, const struct dst *d, struct walk *w, int depth)
{
    char par[PMAX], name[256];
    if (!strcmp(d->guest, "/")) {
        dst_mountroot(v, v->root_mount, "/", &w->parent);
        memset(&w->e, 0, sizeof w->e);
        w->is_root = 1;
        w->e.exists = 1;
        w->e.type = VFS_T_DIR;
        w->e.mi = v->root_mount;
        w->e.kind = v->m[v->root_mount].kind;
        w->e.mountroot = 1;
        w->e.src = SRC_UPPER;
        snprintf(w->e.guest, sizeof w->e.guest, "/");
        snprintf(w->e.host, sizeof w->e.host, "%s", v->m[v->root_mount].upper);
        return 0;
    }
    snprintf(par, sizeof par, "%s", d->guest);
    char *sl = strrchr(par, '/');
    snprintf(name, sizeof name, "%s", sl + 1);
    if (sl == par) sl[1] = 0; else *sl = 0;
    struct dst *pd = malloc(sizeof *pd);
    int r = walk_dir(v, par, pd, depth);
    if (r == 0) {
        w->parent = *pd;
        ent_lookup(v, pd, name, &w->e);
        w->is_root = 0;
    }
    free(pd);
    return r;
}

/* Resolve PATH: on success w->parent is the directory of the final component and w->e
   the component (w->e.exists tells whether it is there).  Fails with ENOENT/ENOTDIR/
   ELOOP/ENAMETOOLONG for the components before the last. */
static int walk(struct vfs *v, const char *path, int follow, struct walk *w, int depth)
{
    if (!path || !*path) { errno = ENOENT; return -1; }
    if (depth > 2 * VFS_SYMLOOP_MAX) { errno = ELOOP; return -1; }
    char *rest = malloc(2 * PMAX), *tmp = malloc(2 * PMAX);
    struct dst *d = malloc(sizeof *d);
    int rc = -1, links = 0;
    size_t pl = strlen(path);
    int must_dir = pl > 1 && path[pl - 1] == '/';
    if (path[0] == '/') snprintf(rest, 2 * PMAX, "%s", path);
    else snprintf(rest, 2 * PMAX, "%s/%s", v->cwd, path);
    if (strlen(rest) >= PMAX) { errno = ENAMETOOLONG; goto out; }
    memset(w, 0, sizeof *w);
    dst_mountroot(v, v->root_mount, "/", d);
    char *p = rest;
    for (;;) {
        while (*p == '/') p++;
        if (!*p) break;                       /* ended in "/", "." or "..": D itself */
        size_t l = strcspn(p, "/");
        if (l >= 256) { errno = ENAMETOOLONG; goto out; }
        char comp[256];
        memcpy(comp, p, l);
        comp[l] = 0;
        p += l;
        while (*p == '/') p++;
        int last = !*p;
        if (!strcmp(comp, ".")) continue;
        if (!strcmp(comp, "..")) {
            if (strcmp(d->guest, "/")) {
                char par[PMAX];
                snprintf(par, sizeof par, "%s", d->guest);
                char *sl = strrchr(par, '/');
                if (sl == par) sl[1] = 0; else *sl = 0;
                if (walk_dir(v, par, d, depth) < 0) goto out;
            }
            continue;
        }
        struct ent *e = &w->e;
        ent_lookup(v, d, comp, e);
        /* host mounts: the rest is the real machine's business */
        if (e->kind == VFS_HOST && e->mountroot && e->exists) {
            char g[2 * PMAX], ng[PMAX];
            snprintf(g, sizeof g, "%s/%s", e->guest, p);
            if (vfs_normalize(g, ng, sizeof ng) < 0) goto out;
            size_t ml = strlen(e->guest);
            if (!strncmp(ng, e->guest, ml) && (ng[ml] == '/' || !ng[ml])) {
                w->parent = *d;
                if (ng[ml]) {
                    struct dst *hd = &w->parent;
                    char *sl = strrchr(ng, '/');
                    snprintf(hd->guest, sizeof hd->guest, "%.*s", (int)(sl - ng), ng);
                    hd->mi = e->mi;
                    hd->synth = 0;
                    snprintf(hd->host, sizeof hd->host, "%s%s", v->m[e->mi].upper, hd->guest + ml);
                    ent_lookup(v, hd, sl + 1, e);
                }
                struct stat st;
                if (must_dir && e->exists && stat(e->host, &st) == 0 && !S_ISDIR(st.st_mode)) { errno = ENOTDIR; goto out; }
                rc = 0;
                goto out;
            }
            snprintf(rest, 2 * PMAX, "%s", ng);
            p = rest;
            dst_mountroot(v, v->root_mount, "/", d);
            continue;
        }
        if (e->exists && e->type == VFS_T_LINK && (!last || follow || must_dir)) {
            if (++links > VFS_SYMLOOP_MAX) { errno = ELOOP; goto out; }
            char t[PMAX];
            if (readlink_ent(v, e, t, sizeof t) < 0) goto out;
            if (!*t) { errno = ENOENT; goto out; }
            snprintf(tmp, 2 * PMAX, "%s/%s", t, p);
            if (strlen(tmp) >= PMAX) { errno = ENAMETOOLONG; goto out; }
            snprintf(rest, 2 * PMAX, "%s", tmp);
            p = rest;
            if (t[0] == '/') dst_mountroot(v, v->root_mount, "/", d);
            continue;
        }
        if (last) {
            w->parent = *d;
            if (must_dir && e->exists && e->type != VFS_T_DIR) { errno = ENOTDIR; goto out; }
            rc = 0;
            goto out;
        }
        if (!e->exists) { errno = ENOENT; goto out; }
        if (e->type != VFS_T_DIR) { errno = ENOTDIR; goto out; }
        struct dst *c = malloc(sizeof *c);
        dst_descend(v, d, e, c);
        *d = *c;
        free(c);
    }
    rc = self_entry(v, d, w, depth);
out:
    free(rest);
    free(tmp);
    free(d);
    return rc;
}

/* ------------------------------------------------------------------ resolution API */
int vfs_resolve(struct vfs *v, const char *path, int flags, struct vfs_res *r)
{
    struct walk *w = malloc(sizeof *w);
    int rc = walk(v, path, !(flags & VFS_NOFOLLOW), w, 0);
    if (rc == 0) {
        memset(r, 0, sizeof *r);
        snprintf(r->guest, sizeof r->guest, "%s", w->e.guest);
        r->exists = w->e.exists;
        r->kind = w->e.kind;
        r->from_upper = w->e.src == SRC_UPPER && is_union(w->e.kind);
        r->from_gen = w->e.src == SRC_GEN;
        r->ie = w->e.exists && w->e.src == SRC_INDEX ? w->e.ie : NULL;
        r->lower = w->e.il;
        r->pinned = w->e.pinned;
        if (w->e.exists && w->e.src != SRC_SYNTH) snprintf(r->host, sizeof r->host, "%s", w->e.host);
        else if (!w->e.exists && !is_union(w->e.kind)) snprintf(r->host, sizeof r->host, "%s", w->e.host);
        if (r->from_upper) {
            struct vfs_meta m;
            if (vfs_meta_get(w->e.host, &m) && m.origin_path[0]) snprintf(r->origin, sizeof r->origin, "%s", m.origin_path);
        }
    }
    free(w);
    return rc;
}

/* ------------------------------------------------------------------ the upper side */
/* make directory D exist in its upper (copy-up of the directory chain) */
static int ensure_upper(struct vfs *v, struct dst *d)
{
    if (d->up_ok || !(is_union(v->m[d->mi].kind) || d->synth)) return 0;
    struct mnt *m = &v->m[d->mi];
    if (!is_union(m->kind)) { errno = EROFS; return -1; }
    struct stat st;
    char cur[PMAX], g[PMAX];
    snprintf(cur, sizeof cur, "%s", m->upper);
    if (stat(cur, &st) < 0 && mkdir(cur, 0755) < 0 && errno != EEXIST) return -1;
    snprintf(g, sizeof g, "%s", m->guest);
    const char *p = d->guest + (strcmp(m->guest, "/") ? strlen(m->guest) : 0);
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        size_t l = strcspn(p, "/");
        char name[256], disk[600], next[PMAX];
        snprintf(name, sizeof name, "%.*s", (int)l, p);
        p += l;
        join(next, sizeof next, g, name);
        snprintf(g, sizeof g, "%s", next);
        if (disk_find(v, cur, name, disk, sizeof disk, &st)) {
            char hp[PMAX];
            join(hp, sizeof hp, cur, disk);
            if (!S_ISDIR(st.st_mode)) { errno = ENOTDIR; return -1; }
            snprintf(cur, sizeof cur, "%s", hp);
            continue;
        }
        disk_new(v, cur, name, disk, sizeof disk);
        char hp[PMAX];
        join(hp, sizeof hp, cur, disk);
        const struct vfs_ientry *ie = v->ix ? vfs_idx_lookup(v->ix, g) : NULL;
        uint32_t vmode = ie && ie->type == VFS_T_DIR ? ie->mode : 0755;
        if (mkdir(hp, (vmode & 0777) | 0700) < 0 && errno != EEXIST) return -1;
        if (ie && ie->type == VFS_T_DIR) {
            struct vfs_meta mt = {.have = 1, .uid = ie->uid, .gid = ie->gid, .mode = ie->mode};
            vfs_meta_set(hp, &mt);
        }
        tr(v, "copy-up", g, "dir", hp);
        snprintf(cur, sizeof cur, "%s", hp);
    }
    snprintf(d->up, sizeof d->up, "%s", cur);
    d->up_ok = 1;
    return 0;
}

static void tmpname(struct vfs *v, const char *dir, char *out, size_t n)
{
    char t[64];
    snprintf(t, sizeof t, VFS_ESC_PREFIX "t.%d.%u", (int)getpid(), v->seq++);
    join(out, n, dir, t);
}

static int copy_data(const char *from, int to)
{
    int fd = open(from, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    char b[65536];
    ssize_t r;
    while ((r = read(fd, b, sizeof b)) > 0) {
        for (ssize_t o = 0; o < r;) {
            ssize_t w = write(to, b + o, (size_t)(r - o));
            if (w < 0) { if (errno == EINTR) continue; int e = errno; close(fd); errno = e; return -1; }
            o += w;
        }
    }
    int e = errno;
    close(fd);
    if (r < 0) { errno = e; return -1; }
    return 0;
}

/* virtual attributes of a lower entry */
static void lower_meta(struct vfs *v, const struct ent *e, struct vfs_meta *m)
{
    memset(m, 0, sizeof *m);
    m->have = 1;
    if (e->src == SRC_INDEX && e->ie) {
        m->uid = e->ie->uid; m->gid = e->ie->gid; m->mode = e->ie->mode;
        if (e->ie->type == VFS_T_FILE) { m->have_origin = 1; memcpy(m->origin_sha, e->ie->sha256, 32); }
    } else {
        struct stat st;
        m->uid = 0; m->gid = 0;
        m->mode = lstat(e->host, &st) == 0 ? st.st_mode & 07777 : 0644;
    }
    snprintf(m->origin_path, sizeof m->origin_path, "%s", e->guest);
    (void)v;
}

/* Copy entry E (in directory D, from a lower) up; with EMPTY the file content is not
   copied (it is about to be truncated).  On success E describes the upper entry. */
static int copy_up(struct vfs *v, struct dst *d, struct ent *e, int empty)
{
    if (e->src == SRC_UPPER) return 0;
    if (e->src != SRC_INDEX && e->src != SRC_GEN && e->src != SRC_SYNTH) { errno = EXDEV; return -1; }
    if (ensure_upper(v, d) < 0) return -1;
    struct vfs_meta m;
    char final[PMAX], tmp[PMAX];
    if (e->src == SRC_SYNTH) {
        memset(&m, 0, sizeof m);
        m.mode = 0755;
    } else lower_meta(v, e, &m);
    disk_new(v, d->up, e->name, e->updisk, sizeof e->updisk);
    join(final, sizeof final, d->up, e->updisk);
    if (e->type == VFS_T_DIR) {
        if (mkdir(final, (m.mode & 0777) | 0700) < 0 && errno != EEXIST) return -1;
        if (e->src != SRC_SYNTH) vfs_meta_set(final, &m);
    } else if (e->type == VFS_T_LINK) {
        char t[PMAX];
        if (readlink_ent(v, e, t, sizeof t) < 0) return -1;
        tmpname(v, d->up, tmp, sizeof tmp);
        if (symlink(t, tmp) < 0) return -1;
        if (rename(tmp, final) < 0) { int er = errno; unlink(tmp); errno = er; return -1; }
    } else if (e->type == VFS_T_FILE) {
        tmpname(v, d->up, tmp, sizeof tmp);
        int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, (m.mode & 0777) | 0600);
        if (fd < 0) return -1;
        if (!empty && copy_data(e->host, fd) < 0) { int er = errno; close(fd); unlink(tmp); errno = er; return -1; }
        fchmod(fd, (m.mode & 0777) | 0600);
        /* the copy keeps the file's time: a change of attributes alone must not look like
           a change of content */
        struct stat ls;
        struct timespec ts[2] = {{0, UTIME_OMIT}, {0, 0}};
        if (e->src == SRC_INDEX && e->ie) ts[1].tv_sec = (time_t)e->ie->mtime;
        else if (lstat(e->host, &ls) == 0) ts[1].tv_sec = ls.st_mtime;
        else ts[1].tv_nsec = UTIME_OMIT;
        if (!empty) futimens(fd, ts);
        close(fd);
        vfs_meta_set(tmp, &m);
        /* (an entry there already: another process's copy, kept; or a stale shadow, a copy
           made under another release, which this copy replaces) */
        if (link(tmp, final) < 0) {
            int er = errno;
            if (er != EEXIST || (stale(e->il, final) && rename(tmp, final) < 0)) {
                if (er == EEXIST) er = errno;
                unlink(tmp);
                errno = er;
                return -1;
            }
        }
        unlink(tmp);
    } else { errno = EPERM; return -1; }
    tr(v, "copy-up", e->guest, e->src == SRC_GEN ? "gen" : "index", final);
    snprintf(e->host, sizeof e->host, "%s", final);
    e->src = SRC_UPPER;
    if (e->type == VFS_T_DIR) { /* the directory's lowers still apply */ }
    return 0;
}

static int set_opaque(const char *updir)
{
    char p[PMAX];
    join(p, sizeof p, updir, VFS_OPAQUE);
    int fd = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    close(fd);
    return 0;
}

/* a whiteout for E in directory D (which has an upper) */
static int make_whiteout(struct vfs *v, struct dst *d, struct ent *e)
{
    if (ensure_upper(v, d) < 0) return -1;
    char w[600], p[PMAX];
    if (!wh_find(v, d->up, e->name, w, sizeof w)) wh_new(v, d->up, e->name, w, sizeof w);
    join(p, sizeof p, d->up, w);
    int fd = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    close(fd);
    struct vfs_meta m = {.have = 1, .mode = 0};
    if (e->ie && e->ie->type == VFS_T_FILE) { m.have_origin = 1; memcpy(m.origin_sha, e->ie->sha256, 32); }
    vfs_meta_set(p, &m);
    tr(v, "whiteout", e->guest, "upper", p);
    return 0;
}

static void drop_whiteout(struct vfs *v, struct dst *d, const char *name)
{
    char w[600], p[PMAX];
    if (!d->up_ok) return;
    if (wh_find(v, d->up, name, w, sizeof w)) {
        join(p, sizeof p, d->up, w);
        unlink(p);
    }
}

/* Remove the ignored stale shadow of E from its directory's upper: the name is about to
   be removed or made anew, and what is left there must not be taken for the new file. */
static void drop_stale(struct dst *d, struct ent *e)
{
    char p[PMAX];
    if (!d->up_ok || !e->staledisk[0]) return;
    join(p, sizeof p, d->up, e->staledisk);
    unlink(p);
    e->staledisk[0] = 0;
}

/* the lowers have something at this name (that a removal must whiteout) */
static int lower_has(const struct dst *d, const struct ent *e)
{
    return d->lowers && (e->gen_has || (e->il != NULL)) && !e->whiteout;
}

static void set_new_meta(struct vfs *v, const char *hp, mode_t mode)
{
    if (v->cuid == v->uid && v->cgid == v->gid && !(mode & 07000)) return;
    struct stat st;
    if (lstat(hp, &st) < 0 || S_ISLNK(st.st_mode)) return;
    struct vfs_meta m = {.have = 1, .uid = v->cuid, .gid = v->cgid, .mode = (st.st_mode & 0777) | (mode & 07000)};
    vfs_meta_set(hp, &m);
}

/* ------------------------------------------------------------------ stat */
static void fill_stat_host(const struct stat *st, struct vfs_stat *s)
{
    memset(s, 0, sizeof *s);
    s->mode = st->st_mode;
    s->uid = st->st_uid; s->gid = st->st_gid;
    s->nlink = (uint32_t)st->st_nlink;
    s->size = (uint64_t)st->st_size;
    s->ino = (uint64_t)st->st_ino;
    s->dev = (uint64_t)st->st_dev;
    s->atime = st->st_atime; s->mtime = st->st_mtime; s->ctime = st->st_ctime;
    s->layer = -1;
}

static uint32_t type_bits(char t)
{
    return t == VFS_T_DIR ? S_IFDIR : t == VFS_T_LINK ? S_IFLNK : S_IFREG;
}

static int ent_stat(struct vfs *v, const struct ent *e, struct vfs_stat *s)
{
    struct stat st;
    if (!e->exists) { errno = ENOENT; return -1; }
    switch (e->src) {
    case SRC_INDEX: {
        const struct vfs_ientry *ie = e->ie;
        memset(s, 0, sizeof *s);
        s->mode = type_bits(ie->type) | ie->mode;
        s->uid = ie->uid; s->gid = ie->gid;
        s->nlink = ie->type == VFS_T_DIR ? 2 : 1;
        s->size = ie->size;
        s->ino = (1ull << 40) | (uint64_t)(ie - vfs_idx_entry(v->ix, 0));
        s->dev = 0x6776780000ull;
        s->atime = s->mtime = s->ctime = ie->mtime;
        s->layer = ie->layer;
        return 0;
    }
    case SRC_SYNTH:
        memset(s, 0, sizeof *s);
        s->mode = S_IFDIR | 0755;
        s->nlink = 2;
        s->ino = (2ull << 40) | (uint64_t)(strlen(e->guest) * 131 + (unsigned char)e->guest[1]);
        s->dev = 0x6776780000ull;
        s->layer = -2;
        return 0;
    case SRC_GEN:
        if (lstat(e->host, &st) < 0) return -1;
        fill_stat_host(&st, s);
        s->uid = 0; s->gid = 0;
        s->layer = -2;
        return 0;
    case SRC_DEV:
        if (lstat(e->host, &st) < 0) return -1;
        fill_stat_host(&st, s);
        return 0;
    default:
        if (lstat(e->host, &st) < 0) return -1;
        fill_stat_host(&st, s);
        if (e->kind != VFS_HOST) {
            struct vfs_meta m;
            s->uid = v->uid; s->gid = v->gid;
            if (!S_ISLNK(st.st_mode) && vfs_meta_get(e->host, &m)) {
                s->uid = m.uid; s->gid = m.gid;
                s->mode = (st.st_mode & S_IFMT) | (m.mode & 07777);
            }
        }
        return 0;
    }
}

int vfs_stat(struct vfs *v, const char *path, struct vfs_stat *s)
{
    struct walk *w = malloc(sizeof *w);
    int rc = walk(v, path, 1, w, 0);
    if (rc == 0) rc = ent_stat(v, &w->e, s);
    free(w);
    return rc;
}

int vfs_lstat(struct vfs *v, const char *path, struct vfs_stat *s)
{
    struct walk *w = malloc(sizeof *w);
    int rc = walk(v, path, 0, w, 0);
    if (rc == 0) rc = ent_stat(v, &w->e, s);
    free(w);
    return rc;
}

int vfs_access(struct vfs *v, const char *path, int amode)
{
    struct vfs_stat s;
    if (vfs_stat(v, path, &s) < 0) return -1;
    if ((amode & X_OK) && !S_ISDIR(s.mode) && !(s.mode & 0111)) { errno = EACCES; return -1; }
    return 0;
}

/* ------------------------------------------------------------------ open */
int vfs_open(struct vfs *v, const char *path, int oflags, mode_t mode)
{
    int creat = oflags & O_CREAT, excl = creat && (oflags & O_EXCL);
    int wr = (oflags & O_ACCMODE) != O_RDONLY || (oflags & O_TRUNC);
    int nofollow = excl || (oflags & O_NOFOLLOW);
    struct walk *w = malloc(sizeof *w);
    int fd = -1;
    if (walk(v, path, !nofollow, w, 0) < 0) goto out;
    struct ent *e = &w->e;
    if ((oflags & O_NOFOLLOW) && e->exists && e->type == VFS_T_LINK && !excl) { errno = ELOOP; goto out; }
    if (e->exists && excl) { errno = EEXIST; goto out; }
    if (e->exists && e->type == VFS_T_DIR && wr) { errno = EISDIR; goto out; }
    if (e->src == SRC_DEV || (!is_union(e->kind) && e->src != SRC_SYNTH && (e->mountroot || !w->parent.synth))) {
        fd = open(e->host, oflags | O_CLOEXEC, mode);
        tr(v, "open", e->guest, "host", e->host);
        goto out;
    }
    if (e->exists) {
        if (e->pinned && wr) { fd = open("/dev/null", O_RDWR | O_CLOEXEC); goto out; }
        if (e->type == VFS_T_DIR) {
            const char *h = e->src == SRC_SYNTH ? v->m[v->root_mount].upper : e->host;
            fd = open(h, (oflags & ~(O_CREAT | O_EXCL | O_TRUNC)) | O_CLOEXEC);
            goto out;
        }
        if (e->type == 'o' && e->src == SRC_UPPER) { fd = open(e->host, (oflags & ~(O_CREAT | O_EXCL)) | O_CLOEXEC); goto out; }
        if (wr && e->src != SRC_UPPER) {
            if (copy_up(v, &w->parent, e, (oflags & O_TRUNC) != 0) < 0) goto out;
        }
        fd = open(e->host, (oflags & ~(O_CREAT | O_EXCL)) | O_CLOEXEC);
        tr(v, "open", e->guest, e->src == SRC_UPPER ? "upper" : e->src == SRC_GEN ? "gen" : "index", e->host);
        goto out;
    }
    if (!creat) { errno = ENOENT; goto out; }
    if (ensure_upper(v, &w->parent) < 0) goto out;
    char hp[PMAX];
    drop_stale(&w->parent, e);
    disk_new(v, w->parent.up, e->name, e->updisk, sizeof e->updisk);
    join(hp, sizeof hp, w->parent.up, e->updisk);
    fd = open(hp, oflags | O_CLOEXEC, mode & 0777);
    if (fd < 0) goto out;
    set_new_meta(v, hp, mode);
    drop_whiteout(v, &w->parent, e->name);
    tr(v, "create", e->guest, "upper", hp);
out:
    free(w);
    return fd;
}

int vfs_mkfifo(struct vfs *v, const char *path, mode_t mode)
{
    struct walk *w = malloc(sizeof *w);
    int rc = -1;
    if (walk(v, path, 0, w, 0) < 0) goto out;
    if (w->e.exists) { errno = EEXIST; goto out; }
    if (!is_union(w->e.kind) && (w->e.mountroot || !w->parent.synth)) { rc = mkfifo(w->e.host, mode); goto out; }
    if (ensure_upper(v, &w->parent) < 0) goto out;
    char hp[PMAX];
    drop_stale(&w->parent, &w->e);
    disk_new(v, w->parent.up, w->e.name, w->e.updisk, sizeof w->e.updisk);
    join(hp, sizeof hp, w->parent.up, w->e.updisk);
    if ((rc = mkfifo(hp, mode & 0777)) == 0) {
        set_new_meta(v, hp, mode);
        drop_whiteout(v, &w->parent, w->e.name);
    }
out:
    free(w);
    return rc;
}

/* the host name a new socket (bind) gets: the parent made to exist in its upper */
int vfs_newname(struct vfs *v, const char *path, char *host, size_t n)
{
    struct walk *w = malloc(sizeof *w);
    int rc = -1;
    if (walk(v, path, 0, w, 0) < 0) goto out;
    if (w->e.exists) {
        if (w->e.src == SRC_UPPER || w->e.src == SRC_HOST || w->e.src == SRC_DEV) { snprintf(host, n, "%s", w->e.host); rc = 0; }
        else errno = EADDRINUSE;
        goto out;
    }
    if (!is_union(w->e.kind) && (w->e.mountroot || !w->parent.synth)) { snprintf(host, n, "%s", w->e.host); rc = 0; goto out; }
    if (ensure_upper(v, &w->parent) < 0) goto out;
    drop_stale(&w->parent, &w->e);
    disk_new(v, w->parent.up, w->e.name, w->e.updisk, sizeof w->e.updisk);
    join(host, n, w->parent.up, w->e.updisk);
    drop_whiteout(v, &w->parent, w->e.name);
    tr(v, "newname", w->e.guest, "upper", host);
    rc = 0;
out:
    free(w);
    return rc;
}

/* ------------------------------------------------------------------ directories */
struct vfs_dir {
    struct vfs_dirent *ents;
    char **names;
    int n, cap, pos;
};

static int dir_has(struct vfs_dir *d, const char *name)
{
    for (int i = 0; i < d->n; i++) if (!strcmp(d->names[i], name)) return 1;
    return 0;
}
static void dir_add(struct vfs_dir *d, const char *name, int type)
{
    if (dir_has(d, name)) return;
    if (d->n == d->cap) {
        d->cap = d->cap ? d->cap * 2 : 32;
        d->names = realloc(d->names, d->cap * sizeof *d->names);
        d->ents = realloc(d->ents, d->cap * sizeof *d->ents);
    }
    d->names[d->n] = strdup(name);
    d->ents[d->n].type = type;
    d->n++;
}

static int dtype_char(struct dirent *de, const char *dir)
{
#ifdef DT_DIR
    switch (de->d_type) {
    case DT_DIR: return VFS_T_DIR;
    case DT_LNK: return VFS_T_LINK;
    case DT_REG: return VFS_T_FILE;
    case DT_FIFO: return 'p';
    case DT_SOCK: return 's';
    default: break;
    }
#endif
    char p[PMAX];
    struct stat st;
    join(p, sizeof p, dir, de->d_name);
    if (lstat(p, &st) < 0) return '?';
    return S_ISFIFO(st.st_mode) ? 'p' : S_ISSOCK(st.st_mode) ? 's' : tchar(st.st_mode);
}

/* the entries of a directory state (without "." and "..") */
static struct vfs_dir *list_dir(struct vfs *v, const struct dst *d)
{
    struct vfs_dir *r = calloc(1, sizeof *r);
    dir_add(r, ".", VFS_T_DIR);
    dir_add(r, "..", VFS_T_DIR);
    int uni = is_union(v->m[d->mi].kind) || d->synth;
    char **wh = NULL;
    int nwh = 0;
    if (!uni) {
        DIR *h = opendir(d->host);
        struct dirent *de;
        while (h && (de = readdir(h))) dir_add(r, de->d_name, dtype_char(de, d->host));
        if (h) closedir(h);
    } else {
        if (d->up_ok) {
            DIR *h = opendir(d->up);
            struct dirent *de;
            while (h && (de = readdir(h))) {
                char g[256];
                if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
                if (wh_guest_name(de->d_name, g, sizeof g)) {
                    wh = realloc(wh, (nwh + 1) * sizeof *wh);
                    wh[nwh++] = strdup(g);
                    continue;
                }
                if (!disk_guest_name(de->d_name, g, sizeof g)) continue;
                /* stale shadows are not listed by their upper entry (the lower one is) */
                const struct vfs_ientry *il = d->ie ? vfs_idx_child(v->ix, d->ie, g) : NULL;
                if (il && il->klass == VFS_C_PROGRAM) {
                    char hp[PMAX];
                    join(hp, sizeof hp, d->up, de->d_name);
                    if (stale(il, hp)) continue;
                }
                dir_add(r, g, dtype_char(de, d->up));
            }
            if (h) closedir(h);
        }
        if (d->lowers) {
            /* whiteouts hide the lowers, unless stale */
            for (int i = 0; i < nwh; i++) {
                const struct vfs_ientry *il = d->ie ? vfs_idx_child(v->ix, d->ie, wh[i]) : NULL;
                char wd[600], hp[PMAX];
                if (il && wh_find(v, d->up, wh[i], wd, sizeof wd)) {
                    join(hp, sizeof hp, d->up, wd);
                    if (stale(il, hp)) { free(wh[i]); wh[i] = NULL; continue; }
                }
                if (!dir_has(r, wh[i])) dir_add(r, wh[i], 'w');   /* placeholder: removed below */
            }
            if (d->gen_ok) {
                DIR *h = opendir(d->gen);
                struct dirent *de;
                while (h && (de = readdir(h))) dir_add(r, de->d_name, dtype_char(de, d->gen));
                if (h) closedir(h);
            }
            if (d->ie) {
                for (uint32_t i = 0; i < d->ie->child_count; i++) {
                    const struct vfs_ientry *c = vfs_idx_entry(v->ix, d->ie->child_start + i);
                    dir_add(r, vfs_idx_str(v->ix, c->name), c->type);
                }
            }
            /* drop the whited-out placeholders */
            int o = 0;
            for (int i = 0; i < r->n; i++) {
                if (r->ents[i].type == 'w') { free(r->names[i]); continue; }
                r->names[o] = r->names[i];
                r->ents[o] = r->ents[i];
                o++;
            }
            r->n = o;
        }
    }
    for (int i = 0; i < nwh; i++) free(wh[i]);
    free(wh);
    /* mount points and the directories leading to them */
    size_t gl = strlen(d->guest);
    for (int i = 0; i < v->nm; i++) {
        const char *m = v->m[i].guest;
        if (!strcmp(m, "/") || i == d->mi) continue;
        const char *rest;
        if (!strcmp(d->guest, "/")) rest = m + 1;
        else if (!strncmp(m, d->guest, gl) && m[gl] == '/') rest = m + gl + 1;
        else continue;
        char name[256];
        snprintf(name, sizeof name, "%.*s", (int)strcspn(rest, "/"), rest);
        if (*name) {
            struct stat st;
            if (!rest[strlen(name)] && v->m[i].kind != VFS_DEV && v->m[i].kind != VFS_HOST && lstat(v->m[i].upper, &st) < 0 && !is_union(v->m[i].kind)) continue;
            if (!rest[strlen(name)] && v->m[i].kind == VFS_HOST && lstat(v->m[i].upper, &st) < 0) continue;
            dir_add(r, name, VFS_T_DIR);
        }
    }
    for (int i = 0; i < r->n; i++) r->ents[i].name = r->names[i];
    return r;
}

struct vfs_dir *vfs_opendir(struct vfs *v, const char *path)
{
    struct dst *d = malloc(sizeof *d);
    struct walk *w = malloc(sizeof *w);
    struct vfs_dir *r = NULL;
    if (walk(v, path, 1, w, 0) < 0) goto out;
    if (!w->e.exists) { errno = ENOENT; goto out; }
    if (w->e.type != VFS_T_DIR) { errno = ENOTDIR; goto out; }
    if (w->e.src == SRC_DEV) {
        memset(d, 0, sizeof *d);
        snprintf(d->guest, sizeof d->guest, "%s", w->e.guest);
        d->mi = w->e.mi;
        snprintf(d->host, sizeof d->host, "%s", w->e.host);
    } else if (w->is_root) dst_mountroot(v, v->root_mount, "/", d);
    else dst_descend(v, &w->parent, &w->e, d);
    if (!is_union(v->m[d->mi].kind) && !d->synth) {
        DIR *h = opendir(d->host);
        if (!h) goto out;
        closedir(h);
    }
    r = list_dir(v, d);
out:
    free(d);
    free(w);
    return r;
}

const struct vfs_dirent *vfs_readdir(struct vfs_dir *d) { return d->pos < d->n ? &d->ents[d->pos++] : NULL; }
void vfs_rewinddir(struct vfs_dir *d) { d->pos = 0; }
long vfs_telldir(struct vfs_dir *d) { return d->pos; }
void vfs_seekdir(struct vfs_dir *d, long pos) { d->pos = pos < 0 ? 0 : pos > d->n ? d->n : (int)pos; }
void vfs_closedir(struct vfs_dir *d)
{
    if (!d) return;
    for (int i = 0; i < d->n; i++) free(d->names[i]);
    free(d->names);
    free(d->ents);
    free(d);
}

static int dir_empty(struct vfs *v, const struct dst *d)
{
    struct vfs_dir *l = list_dir(v, d);
    int empty = l->n <= 2;
    vfs_closedir(l);
    return empty;
}

/* remove everything in an upper directory whose view is empty (whiteouts, the opaque
   marker, temporaries, stale shadows) */
static void clear_upper_dir(const char *up)
{
    DIR *h = opendir(up);
    struct dirent *de;
    char p[PMAX];
    while (h && (de = readdir(h))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        join(p, sizeof p, up, de->d_name);
        unlink(p);
    }
    if (h) closedir(h);
}

int vfs_mkdir(struct vfs *v, const char *path, mode_t mode)
{
    struct walk *w = malloc(sizeof *w);
    int rc = -1;
    if (walk(v, path, 0, w, 0) < 0) goto out;
    struct ent *e = &w->e;
    if (e->exists) { errno = EEXIST; goto out; }
    if (!is_union(e->kind) && (e->mountroot || !w->parent.synth)) { rc = mkdir(e->host, mode); goto out; }
    if (ensure_upper(v, &w->parent) < 0) goto out;
    char hp[PMAX];
    drop_stale(&w->parent, e);
    disk_new(v, w->parent.up, e->name, e->updisk, sizeof e->updisk);
    join(hp, sizeof hp, w->parent.up, e->updisk);
    if (e->whiteout || (e->gen_has && w->parent.lowers) || (e->il && e->il->type == VFS_T_DIR)) {
        /* over a removed lower: opaque from the start */
        char tmp[PMAX];
        tmpname(v, w->parent.up, tmp, sizeof tmp);
        if (mkdir(tmp, mode & 0777) < 0) goto out;
        if (set_opaque(tmp) < 0 || rename(tmp, hp) < 0) {
            int er = errno;
            clear_upper_dir(tmp);
            rmdir(tmp);
            errno = er == ENOTEMPTY ? EEXIST : er;
            goto out;
        }
    } else if (mkdir(hp, mode & 0777) < 0) goto out;
    set_new_meta(v, hp, mode);
    drop_whiteout(v, &w->parent, e->name);
    tr(v, "mkdir", e->guest, "upper", hp);
    rc = 0;
out:
    free(w);
    return rc;
}

static int is_mount_point(struct vfs *v, const struct ent *e) { return e->mountroot || mount_exact(v, e->guest) >= 0; }

int vfs_rmdir(struct vfs *v, const char *path)
{
    struct walk *w = malloc(sizeof *w);
    struct dst *c = malloc(sizeof *c);
    int rc = -1;
    if (walk(v, path, 0, w, 0) < 0) goto out;
    struct ent *e = &w->e;
    if (w->is_root || is_mount_point(v, e)) { errno = EBUSY; goto out; }
    if (!e->exists) { errno = ENOENT; goto out; }
    if (e->type != VFS_T_DIR) { errno = ENOTDIR; goto out; }
    if (!strcmp(strrchr(path, '/') ? strrchr(path, '/') + 1 : path, ".")) { errno = EINVAL; goto out; }
    if (e->src == SRC_SYNTH) { errno = EBUSY; goto out; }
    if (!is_union(e->kind)) { rc = rmdir(e->host); goto out; }
    dst_descend(v, &w->parent, e, c);
    if (!dir_empty(v, c)) { errno = ENOTEMPTY; goto out; }
    if (lower_has(&w->parent, e) && make_whiteout(v, &w->parent, e) < 0) goto out;
    if (e->src == SRC_UPPER) {
        clear_upper_dir(e->host);
        if (rmdir(e->host) < 0) goto out;
    }
    tr(v, "rmdir", e->guest, "upper", e->host);
    rc = 0;
out:
    free(c);
    free(w);
    return rc;
}

int vfs_unlink(struct vfs *v, const char *path)
{
    struct walk *w = malloc(sizeof *w);
    int rc = -1;
    if (walk(v, path, 0, w, 0) < 0) goto out;
    struct ent *e = &w->e;
    if (!e->exists) { errno = ENOENT; goto out; }
#ifdef __APPLE__
    if (e->type == VFS_T_DIR) { errno = EPERM; goto out; }
#else
    if (e->type == VFS_T_DIR) { errno = EISDIR; goto out; }
#endif
    if (e->pinned) { rc = 0; goto out; }
    if (!is_union(e->kind)) { rc = unlink(e->host); goto out; }
    if (lower_has(&w->parent, e) && make_whiteout(v, &w->parent, e) < 0) goto out;
    drop_stale(&w->parent, e);
    if (e->src == SRC_UPPER && unlink(e->host) < 0) goto out;
    tr(v, "unlink", e->guest, "upper", e->host);
    rc = 0;
out:
    free(w);
    return rc;
}

/* copy a whole directory up, every directory in it made opaque (before it moves) */
static int materialize(struct vfs *v, const char *guest)
{
    struct walk *w = malloc(sizeof *w);
    struct dst *d = malloc(sizeof *d);
    int rc = -1;
    if (walk(v, guest, 0, w, 0) < 0) goto out;
    if (copy_up(v, &w->parent, &w->e, 0) < 0) goto out;
    dst_descend(v, &w->parent, &w->e, d);
    if (ensure_upper(v, d) < 0) goto out;
    struct vfs_dir *l = list_dir(v, d);
    rc = 0;
    for (int i = 2; i < l->n && rc == 0; i++) {
        char cg[PMAX];
        join(cg, sizeof cg, guest, l->names[i]);
        struct walk *cw = malloc(sizeof *cw);
        if (walk(v, cg, 0, cw, 0) < 0) rc = -1;
        else if (cw->e.type == VFS_T_DIR) rc = materialize(v, cg);
        else if (cw->e.src != SRC_UPPER) rc = copy_up(v, &cw->parent, &cw->e, 0);
        free(cw);
    }
    vfs_closedir(l);
    if (rc == 0) rc = set_opaque(d->up);
out:
    free(d);
    free(w);
    return rc;
}

int vfs_rename(struct vfs *v, const char *from, const char *to)
{
    struct walk *a = malloc(sizeof *a), *b = malloc(sizeof *b);
    struct dst *c = malloc(sizeof *c);
    int rc = -1;
    /* (both parents are resolved before the source is looked at, as on Solaris and Linux) */
    if (walk(v, from, 0, a, 0) < 0) goto out;
    if (walk(v, to, 0, b, 0) < 0) goto out;
    if (!a->e.exists) { errno = ENOENT; goto out; }
    struct ent *ea = &a->e, *eb = &b->e;
    if (a->is_root || b->is_root || is_mount_point(v, ea) || is_mount_point(v, eb)) { errno = EBUSY; goto out; }
    const char *la = strrchr(from, '/') ? strrchr(from, '/') + 1 : from, *lb = strrchr(to, '/') ? strrchr(to, '/') + 1 : to;
    if (!strcmp(la, ".") || !strcmp(la, "..") || !strcmp(lb, ".") || !strcmp(lb, "..")) { errno = EINVAL; goto out; }
    if (ea->mi != eb->mi) { errno = EXDEV; goto out; }
    if (!strcmp(ea->guest, eb->guest)) { rc = 0; goto out; }
    size_t al = strlen(ea->guest);
    if (ea->type == VFS_T_DIR && !strncmp(eb->guest, ea->guest, al) && eb->guest[al] == '/') { errno = EINVAL; goto out; }
    size_t bl = strlen(eb->guest);
    if (eb->exists && !strncmp(ea->guest, eb->guest, bl) && ea->guest[bl] == '/') { errno = ENOTEMPTY; goto out; }
    if (eb->exists) {
        if (ea->type == VFS_T_DIR && eb->type != VFS_T_DIR) { errno = ENOTDIR; goto out; }
        if (ea->type != VFS_T_DIR && eb->type == VFS_T_DIR) { errno = EISDIR; goto out; }
        if (eb->pinned) { rc = 0; goto out; }
        if (eb->type == VFS_T_DIR) {
            dst_descend(v, &b->parent, eb, c);
            if (!dir_empty(v, c)) { errno = ENOTEMPTY; goto out; }
        }
        if (ea->src == SRC_UPPER && eb->src == SRC_UPPER) {
            struct stat sa, sb;
            if (lstat(ea->host, &sa) == 0 && lstat(eb->host, &sb) == 0 && sa.st_ino == sb.st_ino && sa.st_dev == sb.st_dev) {
                rc = 0;   /* two names of one file: nothing to do */
                goto out;
            }
        }
    }
    if (ea->pinned) { errno = EBUSY; goto out; }
    if (!is_union(ea->kind)) { rc = rename(ea->host, eb->host); goto out; }
    /* the source into the upper */
    if (ea->type == VFS_T_DIR) {
        dst_descend(v, &a->parent, ea, c);
        int lowers_inside = c->lowers;
        int lower_at_dest = eb->il != NULL || eb->gen_has;
        if (lowers_inside || lower_at_dest || ea->src != SRC_UPPER) {
            if (materialize(v, ea->guest) < 0) goto out;
        }
        if (walk(v, from, 0, a, 0) < 0) goto out;   /* refresh after the copy-up */
        if (lowers_inside || lower_at_dest) {
            /* the directory moves with its full content: nothing below the destination
               may show through (materialize made every directory opaque) */
        }
    } else if (ea->src != SRC_UPPER) {
        if (copy_up(v, &a->parent, ea, 0) < 0) goto out;
    }
    /* the destination's directory in the upper (after the copy-up: the walk is fresh) */
    if (walk(v, to, 0, b, 0) < 0) goto out;
    if (ensure_upper(v, &b->parent) < 0) goto out;
    char dest[PMAX];
    if (eb->exists && eb->src == SRC_UPPER) {
        snprintf(dest, sizeof dest, "%s", eb->host);
        if (eb->type == VFS_T_DIR) clear_upper_dir(eb->host);
    } else {
        char disk[600];
        disk_new(v, b->parent.up, eb->name, disk, sizeof disk);
        /* (a case-only rename on a case-insensitive host: the source is the collision) */
        join(dest, sizeof dest, b->parent.up, disk);
    }
    if (lower_has(&a->parent, ea) && make_whiteout(v, &a->parent, ea) < 0) goto out;
    if (rename(ea->host, dest) < 0) goto out;
    drop_whiteout(v, &b->parent, eb->name);
    tr(v, "rename", ea->guest, eb->guest, dest);
    rc = 0;
out:
    free(c);
    free(a);
    free(b);
    return rc;
}

int vfs_link(struct vfs *v, const char *from, const char *to)
{
    struct walk *a = malloc(sizeof *a), *b = malloc(sizeof *b);
    int rc = -1;
    if (walk(v, from, 0, a, 0) < 0) goto out;
    if (!a->e.exists) { errno = ENOENT; goto out; }
    if (walk(v, to, 0, b, 0) < 0) goto out;
    if (b->e.exists) { errno = EEXIST; goto out; }
    if (a->e.type == VFS_T_DIR) { errno = EPERM; goto out; }
    if (a->e.mi != b->e.mi) { errno = EXDEV; goto out; }
    /* (linkat: macOS link() follows a symbolic link, the guest's does not) */
    if (!is_union(a->e.kind)) { rc = linkat(AT_FDCWD, a->e.host, AT_FDCWD, b->e.host, 0); goto out; }
    if (a->e.src != SRC_UPPER && copy_up(v, &a->parent, &a->e, 0) < 0) goto out;
    if (walk(v, to, 0, b, 0) < 0) goto out;
    if (ensure_upper(v, &b->parent) < 0) goto out;
    char disk[600], dest[PMAX];
    drop_stale(&b->parent, &b->e);
    disk_new(v, b->parent.up, b->e.name, disk, sizeof disk);
    join(dest, sizeof dest, b->parent.up, disk);
    if (linkat(AT_FDCWD, a->e.host, AT_FDCWD, dest, 0) < 0) goto out;
    drop_whiteout(v, &b->parent, b->e.name);
    rc = 0;
out:
    free(a);
    free(b);
    return rc;
}

int vfs_symlink(struct vfs *v, const char *target, const char *path)
{
    struct walk *w = malloc(sizeof *w);
    int rc = -1;
    if (walk(v, path, 0, w, 0) < 0) goto out;
    if (w->e.exists) { errno = EEXIST; goto out; }
    if (!is_union(w->e.kind) && (w->e.mountroot || !w->parent.synth)) { rc = symlink(target, w->e.host); goto out; }
    if (ensure_upper(v, &w->parent) < 0) goto out;
    char hp[PMAX];
    drop_stale(&w->parent, &w->e);
    disk_new(v, w->parent.up, w->e.name, w->e.updisk, sizeof w->e.updisk);
    join(hp, sizeof hp, w->parent.up, w->e.updisk);
    if (symlink(target, hp) < 0) goto out;
    drop_whiteout(v, &w->parent, w->e.name);
    tr(v, "symlink", w->e.guest, "upper", hp);
    rc = 0;
out:
    free(w);
    return rc;
}

ssize_t vfs_readlink(struct vfs *v, const char *path, char *buf, size_t n)
{
    struct walk *w = malloc(sizeof *w);
    ssize_t rc = -1;
    if (walk(v, path, 0, w, 0) < 0) goto out;
    if (!w->e.exists) { errno = ENOENT; goto out; }
    if (w->e.type != VFS_T_LINK) { errno = EINVAL; goto out; }
    char t[PMAX];
    if (readlink_ent(v, &w->e, t, sizeof t) < 0) goto out;
    size_t l = strlen(t);
    if (l > n) l = n;
    memcpy(buf, t, l);
    rc = (ssize_t)l;
out:
    free(w);
    return rc;
}

/* the entry, copied up if it is a lower one (attribute changes) */
static int attr_target(struct vfs *v, const char *path, int follow, struct walk *w)
{
    if (walk(v, path, follow, w, 0) < 0) return -1;
    if (!w->e.exists) { errno = ENOENT; return -1; }
    if (w->is_root || w->e.mountroot || w->e.src == SRC_HOST || w->e.src == SRC_DEV || w->e.src == SRC_UPPER) return 0;
    if (w->e.type == VFS_T_DIR) {
        struct dst *c = malloc(sizeof *c);
        dst_descend(v, &w->parent, &w->e, c);
        int r = ensure_upper(v, c);
        if (r == 0) { snprintf(w->e.host, sizeof w->e.host, "%s", c->up); w->e.src = SRC_UPPER; }
        free(c);
        return r;
    }
    return copy_up(v, &w->parent, &w->e, 0);
}

static const char *attr_host(struct vfs *v, struct walk *w)
{
    if (w->is_root || (w->e.mountroot && is_union(w->e.kind))) return v->m[w->e.mi].upper;
    return w->e.host;
}

int vfs_chmod(struct vfs *v, const char *path, mode_t mode)
{
    struct walk *w = malloc(sizeof *w);
    int rc = -1;
    if (walk(v, path, 1, w, 0) < 0) goto out;
    if (w->e.pinned) { rc = w->e.exists ? 0 : (errno = ENOENT, -1); goto out; }
    if (attr_target(v, path, 1, w) < 0) goto out;
    const char *h = attr_host(v, w);
    if (w->e.kind == VFS_HOST || w->e.src == SRC_DEV) { rc = chmod(h, mode); goto out; }
    struct vfs_meta m;
    int had = vfs_meta_get(h, &m);
    struct stat st;
    if (lstat(h, &st) < 0) goto out;
    int isdir = S_ISDIR(st.st_mode);
    if (chmod(h, (mode & 0777) | (isdir ? 0700 : 0600)) < 0) goto out;
    if (had || (mode & 07000) || ((mode & 0777) | (isdir ? 0700 : 0600)) != (mode & 0777)) {
        if (!had) { m.have = 1; m.uid = v->uid; m.gid = v->gid; }
        m.mode = mode & 07777;
        if (vfs_meta_set(h, &m) < 0) goto out;
    }
    rc = 0;
out:
    free(w);
    return rc;
}

int vfs_chown(struct vfs *v, const char *path, uint32_t uid, uint32_t gid, int flags)
{
    struct walk *w = malloc(sizeof *w);
    int rc = -1;
    int follow = !(flags & VFS_NOFOLLOW);
    if (walk(v, path, follow, w, 0) < 0) goto out;
    if (w->e.pinned) { rc = w->e.exists ? 0 : (errno = ENOENT, -1); goto out; }
    if (attr_target(v, path, follow, w) < 0) goto out;
    const char *h = attr_host(v, w);
    if (w->e.kind == VFS_HOST || w->e.src == SRC_DEV) { rc = 0; goto out; }   /* (as a user cannot: no effect) */
    struct stat st;
    if (lstat(h, &st) < 0) goto out;
    if (S_ISLNK(st.st_mode)) { rc = 0; goto out; }
    struct vfs_meta m;
    if (!vfs_meta_get(h, &m)) { m.have = 1; m.uid = v->uid; m.gid = v->gid; m.mode = st.st_mode & 07777; }
    if (uid != (uint32_t)-1) m.uid = uid;
    if (gid != (uint32_t)-1) m.gid = gid;
    rc = vfs_meta_set(h, &m);
out:
    free(w);
    return rc;
}

int vfs_utimes(struct vfs *v, const char *path, int64_t atime, int64_t mtime)
{
    struct walk *w = malloc(sizeof *w);
    int rc = -1;
    if (walk(v, path, 1, w, 0) < 0) goto out;
    if (w->e.pinned) { rc = w->e.exists ? 0 : (errno = ENOENT, -1); goto out; }
    if (attr_target(v, path, 1, w) < 0) goto out;
    struct timeval tv[2] = {{(time_t)atime, 0}, {(time_t)mtime, 0}};
    rc = utimes(attr_host(v, w), tv);
out:
    free(w);
    return rc;
}

int vfs_truncate(struct vfs *v, const char *path, off_t len)
{
    struct walk *w = malloc(sizeof *w);
    int rc = -1;
    if (walk(v, path, 1, w, 0) < 0) goto out;
    if (!w->e.exists) { errno = ENOENT; goto out; }
    if (w->e.type == VFS_T_DIR) { errno = EISDIR; goto out; }
    if (w->e.pinned) { rc = 0; goto out; }
    if (is_union(w->e.kind) && w->e.src != SRC_UPPER && copy_up(v, &w->parent, &w->e, len == 0) < 0) goto out;
    rc = truncate(w->e.host, len);
out:
    free(w);
    return rc;
}

/* ------------------------------------------------------------------ working directory */
int vfs_chdir(struct vfs *v, const char *path)
{
    struct walk *w = malloc(sizeof *w);
    int rc = -1;
    if (walk(v, path, 1, w, 0) < 0) goto out;
    if (!w->e.exists) { errno = ENOENT; goto out; }
    if (w->e.type != VFS_T_DIR) { errno = ENOTDIR; goto out; }
    snprintf(v->cwd, sizeof v->cwd, "%s", w->e.guest);
    rc = 0;
out:
    free(w);
    return rc;
}

const char *vfs_getcwd(const struct vfs *v) { return v->cwd; }

int vfs_set_cwd(struct vfs *v, const char *guest)
{
    char n[PMAX];
    if (!guest || guest[0] != '/' || vfs_normalize(guest, n, sizeof n) < 0) { errno = EINVAL; return -1; }
    snprintf(v->cwd, sizeof v->cwd, "%s", n);
    return 0;
}
