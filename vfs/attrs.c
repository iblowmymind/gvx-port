/* attrs.c - the attributes file of a release (vfs_attrs_make, see vfs.h): what the guest
 * sees as owner, group, mode and class of each file of the layers, and the native twins of
 * the SPARC programs. */
#include "vfs.h"
#include "vfs_internal.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct aent { char *path; int layer; char type; uint32_t uid, gid, mode; int program, sparc; };
struct alist { struct aent *e; size_t n, cap; };

static void add(struct alist *l, const char *path, int layer, char type, const struct stat *st, int program, int sparc)
{
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 4096;
        l->e = realloc(l->e, l->cap * sizeof *l->e);
    }
    struct aent *a = &l->e[l->n++];
    a->path = strdup(path);
    a->layer = layer;
    a->type = type;
    a->uid = (uint32_t)st->st_uid;
    a->gid = (uint32_t)st->st_gid;
    a->mode = st->st_mode & 07777;
    a->program = program;
    a->sparc = sparc;
}

static int file_kind(const char *p, const struct stat *st, int *sparc)
{
    unsigned char h[20];
    *sparc = 0;
    FILE *f = fopen(p, "rb");
    size_t n = 0;
    if (f) { n = fread(h, 1, sizeof h, f); fclose(f); }
    *sparc = n == 20 && !memcmp(h, "\177ELF", 4) && h[4] == 1 && h[5] == 2 && h[16] == 0 && h[17] == 2 && h[18] == 0 && h[19] == 2;
    return *sparc || (st->st_mode & 0111);
}

static int walk(struct alist *l, int layer, const char *dir, const char *gpath, char *err, size_t errlen)
{
    DIR *d = opendir(dir);
    if (!d) { snprintf(err, errlen, "%s: %s", dir, strerror(errno)); return -1; }
    struct dirent *de;
    int rc = 0;
    while (rc == 0 && (de = readdir(d))) {
        const char *nm = de->d_name;
        if (!strcmp(nm, ".") || !strcmp(nm, "..")) continue;
        if (!*gpath && !strcmp(nm, VFS_NATIVE_DIR)) continue;
        char dec[256];
        const char *gname = vfs_name_decode(nm, dec, sizeof dec) ? dec : nm;
        char hp[VFS_PATH_MAX], gp[VFS_PATH_MAX];
        if ((size_t)snprintf(hp, sizeof hp, "%s/%s", dir, nm) >= sizeof hp ||
            (size_t)snprintf(gp, sizeof gp, "%s/%s", gpath, gname) >= sizeof gp) {
            snprintf(err, errlen, "%s/%s: path too long", dir, nm);
            rc = -1;
            break;
        }
        struct stat st;
        if (lstat(hp, &st) < 0) { snprintf(err, errlen, "%s: %s", hp, strerror(errno)); rc = -1; break; }
        if (S_ISDIR(st.st_mode)) {
            add(l, gp, layer, VFS_T_DIR, &st, 0, 0);
            rc = walk(l, layer, hp, gp, err, errlen);
        } else if (S_ISREG(st.st_mode)) {
            int sparc, prog = file_kind(hp, &st, &sparc);
            add(l, gp, layer, VFS_T_FILE, &st, prog, sparc);
        }
        /* (symbolic links: owned by root, mode 0777, as the index makes them) */
    }
    closedir(d);
    return rc;
}

static int bypath(const void *a, const void *b)
{
    const struct aent *x = a, *y = b;
    int c = strcmp(x->path, y->path);
    return c ? c : x->layer - y->layer;
}

static struct aent *find(struct alist *l, const char *path)
{
    size_t lo = 0, hi = l->n;
    while (lo < hi) {
        size_t m = (lo + hi) / 2;
        int c = strcmp(l->e[m].path, path);
        if (!c) return &l->e[m];
        if (c < 0) lo = m + 1; else hi = m;
    }
    return NULL;
}

int vfs_attrs_make(const char *out, const struct vfs_build_layer *layers, int nlayers, const char *native,
                   const char *const *owners, int nowners, char *err, size_t errlen)
{
    struct alist l = {0};
    int rc = 0;
    for (int i = 0; i < nlayers && rc == 0; i++) rc = walk(&l, i, layers[i].dir, "", err, errlen);
    if (rc == 0) {
        /* the topmost layer's entry of each path */
        qsort(l.e, l.n, sizeof *l.e, bypath);
        size_t k = 0;
        for (size_t i = 0; i < l.n; i++) {
            if (k && !strcmp(l.e[k - 1].path, l.e[i].path)) { free(l.e[k - 1].path); l.e[k - 1] = l.e[i]; }
            else l.e[k++] = l.e[i];
        }
        l.n = k;
        /* files of an unprivileged build belong to the build's user: root's in the guest */
        uid_t me = geteuid();
        for (size_t i = 0; i < l.n && me != 0; i++)
            if (l.e[i].uid == (uint32_t)me) { l.e[i].uid = 0; l.e[i].gid = 0; }
    }
    /* owners the build could not give (mockinstall --owners): "path uid gid" */
    for (int i = 0; rc == 0 && i < nowners; i++) {
        FILE *f = fopen(owners[i], "r");
        if (!f) { snprintf(err, errlen, "%s: %s", owners[i], strerror(errno)); rc = -1; break; }
        char line[VFS_PATH_MAX + 64], p[VFS_PATH_MAX];
        unsigned u, g;
        while (fgets(line, sizeof line, f))
            if (sscanf(line, "%4095s %u %u", p, &u, &g) == 3) {
                struct aent *a = find(&l, p);
                if (a) { a->uid = u; a->gid = g; }
            }
        fclose(f);
    }
    FILE *o = rc == 0 ? fopen(out, "w") : NULL;
    if (rc == 0 && !o) { snprintf(err, errlen, "%s: %s", out, strerror(errno)); rc = -1; }
    for (size_t i = 0; rc == 0 && i < l.n; i++) {
        const struct aent *a = &l.e[i];
        char twin[VFS_PATH_MAX + 32] = "-";
        if (a->sparc && native) {
            char np[VFS_PATH_MAX * 2];
            struct stat st;
            snprintf(np, sizeof np, "%s%s", native, a->path);
            if (stat(np, &st) == 0 && S_ISREG(st.st_mode)) snprintf(twin, sizeof twin, "%s%s", VFS_NATIVE_DIR, a->path);
        }
        fprintf(o, "%s %u %u %04o %s - %s\n", a->path, a->uid, a->gid, a->mode, a->program ? "program" : "data", twin);
    }
    if (o && fclose(o) != 0 && rc == 0) { snprintf(err, errlen, "%s: %s", out, strerror(errno)); rc = -1; }
    for (size_t i = 0; i < l.n; i++) free(l.e[i].path);
    free(l.e);
    return rc;
}
