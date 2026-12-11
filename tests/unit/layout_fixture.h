/* layout_fixture.h - a small install directory (gvx_layout) with a release of two layers
 * (root, port-root) for the tests of the layout, exec dispatch and gvxctl.
 *
 *   root:       /opt/XSoft/bin/prog          SPARC program with a native twin
 *               /opt/XSoft/bin/notwin        SPARC program without one
 *               /opt/XSoft/bin/script.sh     "#!/bin/sh"
 *               /opt/XSoft/bin/cscript       "#!/bin/csh -f"
 *               /opt/XSoft/bin/plain         a script without "#!"
 *               /opt/XSoft/etc/conf          text
 *               /scsx -> opt/XSoft/SDS/scsx  (guest symlink)
 *               /opt/XSoft/SDS/scsx/bin/srv  SPARC program with a twin
 *               /opt/XSoft/SDS/scsx/FS/p10   SPARC program with a twin and fixval's stamp
 *   port-root:  /opt/XSoft/bin/pinned        pinned host-native program
 *               .gvx-native/opt/XSoft/bin/prog, .gvx-native/opt/XSoft/SDS/scsx/bin/srv,
 *               .gvx-native/opt/XSoft/SDS/scsx/FS/p10
 *               /opt/XSoft/port/bin/gvsh     gvsh (LF_GVSH: the real one; else a stand-in)
 *               /bin -> usr/bin, /sbin/sh, /usr/bin/<command>, /usr/sbin/swap,
 *               /usr/ucb/echo: links to gvsh, as build.sh makes them
 */
#ifndef GVX_LAYOUT_FIXTURE_H
#define GVX_LAYOUT_FIXTURE_H
#include "layout.h"
#include "vfs_fixture.h"

static const unsigned char lf_sparc_hdr[20] = {0x7f, 'E', 'L', 'F', 1, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 2};

struct lfix { char home[512]; char p[1024]; struct gvx_layout L; };

static inline const char *lfp(struct lfix *f, const char *rel)
{
    snprintf(f->p, sizeof f->p, "%s/%s", f->home, rel);
    return f->p;
}

static inline void lf_bytes(const char *path, const void *b, size_t n, const char *tail, mode_t mode)
{
    char d[1024];
    snprintf(d, sizeof d, "%s", path);
    for (char *s = d + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(d, 0755); *s = '/'; }
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); exit(2); }
    fwrite(b, 1, n, f);
    if (tail) fputs(tail, f);
    fclose(f);
    chmod(path, mode);
}

static inline void lf_copy(const char *from, const char *to, mode_t mode)
{
    FILE *i = fopen(from, "rb");
    if (!i) { perror(from); exit(2); }
    size_t cap = 1 << 20, n = 0, r;
    char *buf = malloc(cap);
    while (buf && (r = fread(buf + n, 1, cap - n, i)) > 0)
        if ((n += r) == cap) buf = realloc(buf, cap *= 2);
    fclose(i);
    if (!buf) { perror("lf_copy"); exit(2); }
    lf_bytes(to, buf, n, NULL, mode);
    free(buf);
}

/* a host-native executable (any will do: it is never run by the tests) */
static inline const char *lf_native(void)
{
    static const char *const c[] = {"/bin/true", "/usr/bin/true", NULL};
    for (int i = 0; c[i]; i++) if (access(c[i], X_OK) == 0) return c[i];
    return "/bin/sh";
}

/* the command names the fixture links to gvsh */
static const char *const lf_cmds[] = {"sh", "ksh", "cat", "ls", "pwd", "awk", "nawk", "echo", "line", "uname", "sed",
                                      "grep", "date", "cp", "rm", "mkdir", "test", "ps", "cut", "true", "head", "wc", "lp", NULL};

static inline void lf_link(struct lfix *f, const char *target, const char *rel)
{
    char d[1024];
    snprintf(d, sizeof d, "%s/releases/r1/port-root/%s", f->home, rel);
    for (char *s = d + strlen(f->home) + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(d, 0755); *s = '/'; }
    if (symlink(target, d) < 0) { perror(d); exit(2); }
}

static inline void lf_init(struct lfix *f, int sds)
{
    const char *t = getenv("TMPDIR");
    snprintf(f->home, sizeof f->home, "%s/gvxlayout.XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(f->home)) { perror("mkdtemp"); exit(2); }
    lf_bytes(lfp(f, "releases/r1/root/opt/XSoft/bin/prog"), lf_sparc_hdr, 20, "prog body\n", 0755);
    lf_bytes(lfp(f, "releases/r1/root/opt/XSoft/bin/notwin"), lf_sparc_hdr, 20, "other body\n", 0755);
    fx_write(lfp(f, "releases/r1/root/opt/XSoft/bin/script.sh"), "#!/bin/sh\necho hi\n");
    fx_write(lfp(f, "releases/r1/root/opt/XSoft/bin/cscript"), "#!/bin/csh -f\necho hi\n");
    fx_write(lfp(f, "releases/r1/root/opt/XSoft/bin/plain"), "echo plain\n");
    fx_write(lfp(f, "releases/r1/root/opt/XSoft/etc/conf"), "conf\n");
    chmod(lfp(f, "releases/r1/root/opt/XSoft/bin/script.sh"), 0755);
    chmod(lfp(f, "releases/r1/root/opt/XSoft/bin/cscript"), 0755);
    chmod(lfp(f, "releases/r1/root/opt/XSoft/bin/plain"), 0755);
    lf_bytes(lfp(f, "releases/r1/root/opt/XSoft/SDS/scsx/bin/srv"), lf_sparc_hdr, 20, "server body\n", 0755);
    lf_bytes(lfp(f, "releases/r1/root/opt/XSoft/SDS/scsx/FS/p10"), lf_sparc_hdr, 20,
             "file server body\n#VCS/00/58adm/FS/0053057381/........../\n", 0755);
    if (symlink("opt/XSoft/SDS/scsx", lfp(f, "releases/r1/root/scsx")) < 0) { perror("symlink"); exit(2); }
    lf_copy(lf_native(), lfp(f, "releases/r1/port-root/opt/XSoft/bin/pinned"), 0755);
    lf_copy(lf_native(), lfp(f, "releases/r1/port-root/.gvx-native/opt/XSoft/bin/prog"), 0755);
    lf_copy(lf_native(), lfp(f, "releases/r1/port-root/.gvx-native/opt/XSoft/SDS/scsx/bin/srv"), 0755);
    lf_copy(lf_native(), lfp(f, "releases/r1/port-root/.gvx-native/opt/XSoft/SDS/scsx/FS/p10"), 0755);
#ifdef LF_GVSH
    lf_copy(LF_GVSH, lfp(f, "releases/r1/port-root/opt/XSoft/port/bin/gvsh"), 0755);
#else
    lf_copy(lf_native(), lfp(f, "releases/r1/port-root/opt/XSoft/port/bin/gvsh"), 0755);
#endif
    lf_link(f, "usr/bin", "bin");
    lf_link(f, "../opt/XSoft/port/bin/gvsh", "sbin/sh");
    lf_link(f, "../../opt/XSoft/port/bin/gvsh", "usr/sbin/swap");
    lf_link(f, "../../opt/XSoft/port/bin/gvsh", "usr/ucb/echo");
    for (int i = 0; lf_cmds[i]; i++) {
        char rel[64];
        snprintf(rel, sizeof rel, "usr/bin/%s", lf_cmds[i]);
        lf_link(f, "../../opt/XSoft/port/bin/gvsh", rel);
    }
    fx_write(lfp(f, "releases/r1/attrs"),
             "/opt/XSoft/bin/prog 0 2 0755 program - .gvx-native/opt/XSoft/bin/prog\n"
             "/opt/XSoft/bin/notwin 0 2 0755 program - -\n"
             "/opt/XSoft/SDS/scsx/bin/srv 0 5 04755 program - .gvx-native/opt/XSoft/SDS/scsx/bin/srv\n"
             "/opt/XSoft/SDS/scsx/FS/p10 0 5 0755 program - .gvx-native/opt/XSoft/SDS/scsx/FS/p10\n"
             "/opt/XSoft/bin/pinned 0 0 04755 program pinned -\n");
    struct vfs_build_layer layers[2];
    char l0[600], l1[600], a[600], out[600], err[512];
    snprintf(l0, sizeof l0, "%s/releases/r1/root", f->home);
    snprintf(l1, sizeof l1, "%s/releases/r1/port-root", f->home);
    snprintf(a, sizeof a, "%s/releases/r1/attrs", f->home);
    layers[0].name = "root"; layers[0].dir = l0;
    layers[1].name = "port-root"; layers[1].dir = l1;
    snprintf(out, sizeof out, "%s/releases/r1/%s", f->home, sds ? "vfs-sds.idx" : "vfs-nosds.idx");
    if (vfs_idx_build(out, layers, 2, a, err, sizeof err) < 0) { fprintf(stderr, "index: %s\n", err); exit(2); }
    if (gvx_layout_init(&f->L, f->home, "r1", sds, "/nonexistent-home") < 0) { perror("layout"); exit(2); }
    if (gvx_layout_mkdirs(&f->L) < 0) { perror("mkdirs"); exit(2); }
}

static inline void lf_cleanup(struct lfix *f)
{
    if (!getenv("TEST_KEEP")) fx_rm(f->home);
}
#endif
