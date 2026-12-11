/*
 * gvxidx - build and inspect libgvxvfs release indexes.
 *
 *   gvxidx build OUT.idx [--attrs FILE] NAME=DIR...   layers bottom first
 *   gvxidx attrs OUT [--native DIR] [--owners FILE]... NAME=DIR...
 *                                                     the attributes file of the layers
 *   gvxidx manifest IDX OUT.json [HEAD-JSON]          the manifest of an index
 *   gvxidx attrs-of IDX OUT                           the attributes file an index was built with
 *   gvxidx sums DIR OUT                               "sha256  path" of every file of a tree
 *   gvxidx meta FILE                                  the VFS metadata of an upper file
 *   gvxidx dump IDX                                   one line per entry
 *   gvxidx lookup IDX PATH                            one entry
 *   gvxidx escape DIR                                 the on-disk name rule on a tree
 */
#include "vfs.h"
#include "vfs_internal.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int usage(void)
{
    fprintf(stderr, "usage: gvxidx build OUT.idx [--attrs FILE] NAME=DIR...\n"
                    "       gvxidx attrs OUT [--native DIR] [--owners FILE]... NAME=DIR...\n"
                    "       gvxidx manifest IDX OUT.json [HEAD-JSON]\n"
                    "       gvxidx attrs-of IDX OUT\n"
                    "       gvxidx sums DIR OUT\n"
                    "       gvxidx meta FILE\n"
                    "       gvxidx dump IDX\n"
                    "       gvxidx lookup IDX PATH\n"
                    "       gvxidx escape DIR\n");
    return 2;
}

static const char *const klass[] = {"data", "config", "program"};

static void show(const struct vfs_idx *ix, const struct vfs_ientry *e)
{
    char p[VFS_PATH_MAX], h[65];
    vfs_sha256_hex(e->sha256, h);
    printf("%c %04o %u:%u %-7s L%u %s%s %s", e->type, e->mode, e->uid, e->gid,
           e->klass < 3 ? klass[e->klass] : "?", e->layer, (e->flags & VFS_F_PINNED) ? "pinned " : "",
           vfs_idx_path(ix, e, p, sizeof p), e->type == VFS_T_FILE ? h : "");
    if (e->type == VFS_T_LINK) printf("-> %s", vfs_idx_str(ix, e->link));
    if (e->native) printf(" native=%s", vfs_idx_str(ix, e->native));
    putchar('\n');
}

static int namecmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* the regular files below dir/rel, sorted by path, with their sha256 (release.sha256 of a
   release: OUT itself is left out) */
static int sums(FILE *o, const char *dir, const char *rel, const char *skip)
{
    char p[VFS_PATH_MAX];
    snprintf(p, sizeof p, "%s%s%s", dir, *rel ? "/" : "", rel);
    DIR *d = opendir(p);
    if (!d) { fprintf(stderr, "gvxidx: %s: %s\n", p, strerror(errno)); return -1; }
    struct dirent *e;
    char **names = NULL;
    size_t n = 0, cap = 0;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (n == cap) names = realloc(names, (cap = cap ? 2 * cap : 64) * sizeof *names);
        names[n++] = strdup(e->d_name);
    }
    closedir(d);
    if (n) qsort(names, n, sizeof *names, namecmp);
    int rc = 0;
    for (size_t i = 0; i < n; i++) {
        char r[VFS_PATH_MAX], h[2 * VFS_PATH_MAX];
        snprintf(r, sizeof r, "%s%s%s", rel, *rel ? "/" : "", names[i]);
        snprintf(h, sizeof h, "%s/%s", dir, r);
        struct stat st;
        if (rc == 0 && lstat(h, &st) == 0) {
            if (S_ISDIR(st.st_mode)) rc = sums(o, dir, r, skip);
            else if (S_ISREG(st.st_mode) && strcmp(r, skip)) {
                uint8_t sh[32];
                char hx[65];
                if (vfs_sha256_file(h, sh) < 0) { fprintf(stderr, "gvxidx: %s: %s\n", h, strerror(errno)); rc = -1; }
                else { vfs_sha256_hex(sh, hx); fprintf(o, "%s  %s\n", hx, r); }
            }
        }
        free(names[i]);
    }
    free(names);
    return rc;
}

int main(int argc, char **argv)
{
    if (argc < 3) return usage();
    const char *cmd = argv[1];
    if (!strcmp(cmd, "build")) {
        const char *out = argv[2], *attrs = NULL;
        struct vfs_build_layer *l = calloc((size_t)argc, sizeof *l);
        int n = 0;
        for (int i = 3; i < argc; i++) {
            if (!strcmp(argv[i], "--attrs") && i + 1 < argc) { attrs = argv[++i]; continue; }
            char *eq = strchr(argv[i], '=');
            if (!eq) return usage();
            *eq = 0;
            l[n].name = argv[i];
            l[n].dir = eq + 1;
            n++;
        }
        if (!n) return usage();
        char err[1024];
        if (vfs_idx_build(out, l, n, attrs, err, sizeof err) < 0) {
            fprintf(stderr, "gvxidx: %s\n", err);
            return 1;
        }
        free(l);
        return 0;
    }
    if (!strcmp(cmd, "attrs")) {
        const char *native = NULL;
        struct vfs_build_layer *l = calloc((size_t)argc, sizeof *l);
        const char **own = calloc((size_t)argc, sizeof *own);
        int n = 0, no = 0;
        for (int i = 3; i < argc; i++) {
            if (!strcmp(argv[i], "--native") && i + 1 < argc) { native = argv[++i]; continue; }
            if (!strcmp(argv[i], "--owners") && i + 1 < argc) { own[no++] = argv[++i]; continue; }
            char *eq = strchr(argv[i], '=');
            if (!eq) return usage();
            *eq = 0;
            l[n].name = argv[i];
            l[n].dir = eq + 1;
            n++;
        }
        if (!n) return usage();
        char err[1024];
        int r = vfs_attrs_make(argv[2], l, n, native, own, no, err, sizeof err);
        if (r < 0) fprintf(stderr, "gvxidx: %s\n", err);
        free(l);
        free(own);
        return r < 0;
    }
    if (!strcmp(cmd, "sums") && argc == 4) {
        FILE *o = fopen(argv[3], "w");
        if (!o) { perror(argv[3]); return 1; }
        /* OUT inside DIR: not listed */
        const char *skip = "";
        size_t dl = strlen(argv[2]);
        if (!strncmp(argv[3], argv[2], dl) && argv[3][dl] == '/') skip = argv[3] + dl + 1;
        int r = sums(o, argv[2], "", skip);
        if (fclose(o) != 0) r = -1;
        return r < 0;
    }
    if (!strcmp(cmd, "meta") && argc == 3) {
        struct vfs_meta m;
        if (!vfs_meta_get(argv[2], &m) || !m.have) { fprintf(stderr, "gvxidx: %s: no VFS metadata\n", argv[2]); return 1; }
        printf("uid=%u gid=%u mode=%04o", m.uid, m.gid, m.mode);
        if (m.have_origin) {
            char hx[65];
            vfs_sha256_hex(m.origin_sha, hx);
            printf(" origin=%s", hx);
        }
        if (m.origin_path[0]) printf(" path=%s", m.origin_path);
        putchar('\n');
        return 0;
    }
    if (!strcmp(cmd, "escape")) {
        int r = vfs_disk_escape_tree(argv[2]);
        if (r < 0) { perror(argv[2]); return 1; }
        printf("%d renamed\n", r);
        return 0;
    }
    struct vfs_idx *ix = vfs_idx_open(argv[2]);
    if (!ix) { perror(argv[2]); return 1; }
    int rc = 0;
    if (!strcmp(cmd, "dump")) {
        for (uint32_t i = 0; i < vfs_idx_count(ix); i++) show(ix, vfs_idx_entry(ix, i));
    } else if (!strcmp(cmd, "lookup") && argc == 4) {
        const struct vfs_ientry *e = vfs_idx_lookup(ix, argv[3]);
        if (e) show(ix, e);
        else { fprintf(stderr, "gvxidx: %s: not in the index\n", argv[3]); rc = 1; }
    } else if (!strcmp(cmd, "attrs-of") && argc == 4) {
        FILE *o = fopen(argv[3], "w");
        if (!o) { perror(argv[3]); rc = 1; }
        for (uint32_t i = 1; o && i < vfs_idx_count(ix); i++) {
            const struct vfs_ientry *e = vfs_idx_entry(ix, i);
            char p[VFS_PATH_MAX];
            fprintf(o, "%s %u %u %04o %s %s %s\n", vfs_idx_path(ix, e, p, sizeof p), e->uid, e->gid, e->mode,
                    e->klass < 3 ? klass[e->klass] : "data", (e->flags & VFS_F_PINNED) ? "pinned" : "-",
                    e->native ? vfs_idx_str(ix, e->native) : "-");
        }
        if (o && fclose(o) != 0) { perror(argv[3]); rc = 1; }
    } else if (!strcmp(cmd, "manifest") && argc >= 4) {
        if (vfs_idx_manifest(ix, argv[3], argc > 4 ? argv[4] : NULL) < 0) { perror(argv[3]); rc = 1; }
    } else rc = usage();
    vfs_idx_close(ix);
    return rc;
}
