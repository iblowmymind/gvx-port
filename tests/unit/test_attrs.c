/* test_attrs.c - the attributes file of a release (vfs_attrs_make) and an index built
 * from it. */
#include "harness.h"
#include "vfs_fixture.h"
#include <sys/stat.h>

static char base[512], p[1024];
static const char *P(const char *rel) { snprintf(p, sizeof p, "%s/%s", base, rel); return p; }

static void mk(const char *rel, const void *b, size_t n, mode_t mode)
{
    char d[1024];
    snprintf(d, sizeof d, "%s", P(rel));
    for (char *s = d + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(d, 0755); *s = '/'; }
    FILE *f = fopen(d, "w");
    fwrite(b, 1, n, f);
    fclose(f);
    chmod(d, mode);
}

static int line_of(const char *file, const char *path, char *out, size_t n)
{
    FILE *f = fopen(file, "r");
    if (!f) return 0;
    char l[2048];
    size_t pl = strlen(path);
    int found = 0;
    while (fgets(l, sizeof l, f))
        if (!strncmp(l, path, pl) && l[pl] == ' ') { l[strcspn(l, "\n")] = 0; snprintf(out, n, "%s", l); found = 1; break; }
    fclose(f);
    return found;
}

TEST(attrs_of_layers)
{
    static const unsigned char sparc[24] = {0x7f, 'E', 'L', 'F', 1, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 2, 'x', 'y', 'z', '\n'};
    mk("root/bin/prog", sparc, sizeof sparc, 04755);
    mk("root/bin/notwin", sparc, sizeof sparc, 0755);
    mk("root/bin/script", "#!/bin/sh\n", 10, 0755);
    mk("root/etc/data", "d\n", 2, 0644);
    mk("root/etc/changed", "old\n", 4, 0644);
    mk("sds/etc/changed", "new\n", 4, 0600);
    mk("port/.gvx-native/bin/prog", "native", 6, 0755);
    mk("port/usr/sbin/psrinfo", "#!/bin/sh\n", 10, 0755);
    char own[1024];
    snprintf(own, sizeof own, "%s", P("owners"));
    FILE *f = fopen(own, "w");
    fprintf(f, "/etc/data 26784 26784\n/bin 2 2\n/nonexistent 1 1\n");
    fclose(f);
    char d0[1024], d1[1024], d2[1024], nat[1024], out[1024], err[512];
    snprintf(d0, sizeof d0, "%s", P("root"));
    snprintf(d1, sizeof d1, "%s", P("sds"));
    snprintf(d2, sizeof d2, "%s", P("port"));
    snprintf(nat, sizeof nat, "%s", P("port/.gvx-native"));
    snprintf(out, sizeof out, "%s", P("attrs"));
    struct vfs_build_layer l[3] = {{"root", d0}, {"variants/sds", d1}, {"port-root", d2}};
    const char *owners[1] = {own};
    REQUIRE(vfs_attrs_make(out, l, 3, nat, owners, 1, err, sizeof err) == 0);
    char line[2048];
    REQUIRE(line_of(out, "/bin/prog", line, sizeof line));
    CHECK_STREQ(line, "/bin/prog 0 0 4755 program - .gvx-native/bin/prog");
    REQUIRE(line_of(out, "/bin/notwin", line, sizeof line));
    CHECK_STREQ(line, "/bin/notwin 0 0 0755 program - -");
    REQUIRE(line_of(out, "/bin/script", line, sizeof line));
    CHECK_STREQ(line, "/bin/script 0 0 0755 program - -");
    REQUIRE(line_of(out, "/etc/data", line, sizeof line));
    CHECK_STREQ(line, "/etc/data 26784 26784 0644 data - -");
    REQUIRE(line_of(out, "/etc/changed", line, sizeof line));
    CHECK_STREQ(line, "/etc/changed 0 0 0600 data - -");
    REQUIRE(line_of(out, "/bin", line, sizeof line));
    CHECK_STREQ(line, "/bin 2 2 0755 data - -");
    CHECK(line_of(out, "/usr/sbin/psrinfo", line, sizeof line));
    CHECK(!line_of(out, "/.gvx-native", line, sizeof line));
    CHECK(!line_of(out, "/.gvx-native/bin/prog", line, sizeof line));
    /* the index takes it */
    char idx[1024];
    snprintf(idx, sizeof idx, "%s", P("t.idx"));
    REQUIRE(vfs_idx_build(idx, l, 3, out, err, sizeof err) == 0);
    struct vfs_idx *ix = vfs_idx_open(idx);
    REQUIRE(ix);
    const struct vfs_ientry *e = vfs_idx_lookup(ix, "/bin/prog");
    REQUIRE(e);
    CHECK_EQ(e->mode, 04755u);
    CHECK_STREQ(vfs_idx_str(ix, e->native), ".gvx-native/bin/prog");
    e = vfs_idx_lookup(ix, "/etc/data");
    REQUIRE(e);
    CHECK_EQ(e->uid, 26784u);
    CHECK_EQ(e->layer, 0u);
    e = vfs_idx_lookup(ix, "/etc/changed");
    REQUIRE(e);
    CHECK_EQ(e->layer, 1u);
    vfs_idx_close(ix);
    /* a missing layer: an error */
    struct vfs_build_layer bad[1] = {{"root", "/nonexistent/layer"}};
    CHECK_EQ(vfs_attrs_make(out, bad, 1, NULL, NULL, 0, err, sizeof err), -1);
    CHECK(strstr(err, "/nonexistent/layer") != NULL);
}

int main(void)
{
    const char *t = getenv("TMPDIR");
    snprintf(base, sizeof base, "%s/gvxattrs.XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(base)) { perror("mkdtemp"); return 2; }
    RUN(attrs_of_layers);
    if (!getenv("TEST_KEEP")) fx_rm(base);
    return harness_done();
}
