/*
 * gvxidx - build and inspect libgvxvfs release indexes.
 *
 *   gvxidx build OUT.idx [--attrs FILE] NAME=DIR...   layers bottom first
 *   gvxidx attrs OUT [--native DIR] [--owners FILE]... NAME=DIR...
 *                                                     the attributes file of the layers
 *   gvxidx manifest IDX OUT.json [HEAD-JSON]          the manifest of an index
 *   gvxidx dump IDX                                   one line per entry
 *   gvxidx lookup IDX PATH                            one entry
 *   gvxidx escape DIR                                 the on-disk name rule on a tree
 */
#include "vfs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int usage(void)
{
    fprintf(stderr, "usage: gvxidx build OUT.idx [--attrs FILE] NAME=DIR...\n"
                    "       gvxidx attrs OUT [--native DIR] [--owners FILE]... NAME=DIR...\n"
                    "       gvxidx manifest IDX OUT.json [HEAD-JSON]\n"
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
    } else if (!strcmp(cmd, "manifest") && argc >= 4) {
        if (vfs_idx_manifest(ix, argv[3], argc > 4 ? argv[4] : NULL) < 0) { perror(argv[3]); rc = 1; }
    } else rc = usage();
    vfs_idx_close(ix);
    return rc;
}
