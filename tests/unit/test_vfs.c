/* test_vfs.c - unit tests of libgvxvfs (plan section 13.1).  Every test runs twice: with
 * casefold off and with casefold on (emulated on case-sensitive hosts). */
#include "harness.h"
#include "vfs_fixture.h"
#include "vfs_internal.h"
#include <sys/time.h>
#include <dirent.h>
#include <sys/wait.h>

static int cf = VFS_CASEFOLD_OFF;
static struct fixture F;
static struct vfs *V;

static void setup(void)
{
    fx_init(&F, NULL);
    V = fx_open(&F, cf);
    if (!V) { perror("vfs_new"); exit(2); }
}
static void teardown(void)
{
    vfs_free(V);
    fx_cleanup(&F);
}

/* the host path of guest path p (through vfs_resolve) */
static const char *host_of(const char *p)
{
    static struct vfs_res r;
    if (vfs_resolve(V, p, VFS_NOFOLLOW, &r) < 0) return "<ERR>";
    return r.host;
}
static int host_exists(const char *rel)
{
    struct stat st;
    return lstat(fxp(&F, rel), &st) == 0;
}

TEST(index_build_and_lookup)
{
    setup();
    struct vfs_idx *ix = vfs_idx_open(F.idx);
    REQUIRE(ix);
    CHECK_EQ(vfs_idx_nlayers(ix), 2);
    CHECK_STREQ(vfs_idx_layer(ix, 1), "port-root");
    const struct vfs_ientry *e = vfs_idx_lookup(ix, "/etc/motd");
    REQUIRE(e);
    CHECK_EQ(e->layer, 1);
    CHECK_EQ(e->type, VFS_T_FILE);
    uint8_t h[32];
    CHECK_EQ(vfs_sha256_file(fxp(&F, "rel/port-root/etc/motd"), h), 0);
    CHECK(!memcmp(h, e->sha256, 32));
    e = vfs_idx_lookup(ix, "/opt/app/bin/native");
    REQUIRE(e);
    CHECK(e->flags & VFS_F_PINNED);
    CHECK_EQ(e->klass, VFS_C_PROGRAM);
    e = vfs_idx_lookup(ix, "/etc/passwd");
    REQUIRE(e);
    CHECK_EQ(e->gid, 3);
    CHECK_EQ(e->klass, VFS_C_CONFIG);
    const struct vfs_ientry *d = vfs_idx_lookup(ix, "/opt/app/data");
    REQUIRE(d);
    CHECK_EQ(d->child_count, 4);   /* a b d sub: merged from both layers */
    char buf[256];
    CHECK_STREQ(vfs_idx_path(ix, vfs_idx_child(ix, d, "sub"), buf, sizeof buf), "/opt/app/data/sub");
    CHECK(vfs_idx_lookup(ix, "/opt/app/data/zz") == NULL);
    CHECK(vfs_idx_lookup(ix, "/lnk/abs")->type == VFS_T_LINK);
    CHECK_STREQ(vfs_idx_str(ix, vfs_idx_lookup(ix, "/lnk/abs")->link), "/opt/app/lib");
    char man[600];
    snprintf(man, sizeof man, "%s/manifest.json", F.dir);
    CHECK_EQ(vfs_idx_manifest(ix, man, NULL), 0);
    FILE *mf = fopen(man, "r");
    CHECK(mf != NULL);
    if (mf) {
        char all[65536];
        size_t n = fread(all, 1, sizeof all - 1, mf);
        all[n] = 0;
        fclose(mf);
        CHECK(strstr(all, "\"path\": \"etc/motd\"") != NULL);
    }
    vfs_idx_close(ix);
    teardown();
}

TEST(index_rejects_reserved_names)
{
    setup();
    fx_write(fxp(&F, "bad/.wh.x"), "x");
    struct vfs_build_layer l = {"bad", fxp(&F, "bad")};
    char err[256] = "";
    char out[600];
    snprintf(out, sizeof out, "%s/bad.idx", F.dir);
    CHECK_EQ(vfs_idx_build(out, &l, 1, NULL, err, sizeof err), -1);
    CHECK(strstr(err, "reserved") != NULL);
    teardown();
}

TEST(read_through_lowers)
{
    setup();
    CHECK_STREQ(fx_cat(V, "/etc/motd"), "new motd\n");
    CHECK_STREQ(fx_cat(V, "/etc/passwd"), "root:x:0:0::/:/sbin/sh\n");
    CHECK_STREQ(fx_cat(V, "/opt/app/data/sub/c"), "C\n");
    struct vfs_stat s;
    CHECK_EQ(vfs_stat(V, "/etc/passwd", &s), 0);
    CHECK_EQ(s.mode, S_IFREG | 0644);
    CHECK_EQ(s.gid, 3);
    CHECK_EQ(s.size, 23);
    CHECK_EQ(s.layer, 0);
    CHECK_EQ(vfs_stat(V, "/opt/app/bin/prog", &s), 0);
    CHECK_EQ(s.layer, 1);
    CHECK_EQ(s.mode, S_IFREG | 0755);
    CHECK_EQ(vfs_stat(V, "/opt/app", &s), 0);
    CHECK(S_ISDIR(s.mode));
    CHECK_EQ(vfs_stat(V, "/nope", &s), -1);
    CHECK_EQ(errno, ENOENT);
    CHECK_EQ(vfs_stat(V, "/etc/passwd/x", &s), -1);
    CHECK_EQ(errno, ENOTDIR);
    CHECK_EQ(vfs_open(V, "/opt/app/zz", O_RDONLY, 0), -1);
    CHECK_EQ(errno, ENOENT);
    /* nothing was written into the upper by reading */
    CHECK(!host_exists("data/root/etc"));
    teardown();
}

TEST(symlinks)
{
    setup();
    CHECK_STREQ(fx_cat(V, "/lnk/abs/libx.so"), "lib\n");
    CHECK_STREQ(fx_cat(V, "/lnk/rel"), "new motd\n");
    CHECK_STREQ(fx_cat(V, "/lnk/dangling"), "<ERR>");
    CHECK_EQ(errno, ENOENT);
    char b[256];
    ssize_t n = vfs_readlink(V, "/lnk/abs", b, sizeof b);
    CHECK_EQ(n, 12);
    b[n > 0 ? n : 0] = 0;
    CHECK_STREQ(b, "/opt/app/lib");
    struct vfs_stat s;
    CHECK_EQ(vfs_lstat(V, "/lnk/abs", &s), 0);
    CHECK(S_ISLNK(s.mode));
    CHECK_EQ(vfs_stat(V, "/lnk/abs", &s), 0);
    CHECK(S_ISDIR(s.mode));
    /* new links in the upper: absolute targets are the guest's, not the host's */
    CHECK_EQ(vfs_symlink(V, "/etc/passwd", "/opt/pw"), 0);
    CHECK_STREQ(fx_cat(V, "/opt/pw"), "root:x:0:0::/:/sbin/sh\n");
    CHECK_EQ(vfs_symlink(V, "app/data", "/opt/dl"), 0);
    CHECK_STREQ(fx_cat(V, "/opt/dl/b"), "B\n");
    CHECK_STREQ(fx_cat(V, "/opt/dl/../data/a"), "A\n");   /* ".." of the link's target */
    CHECK_EQ(vfs_symlink(V, "x", "/opt/pw"), -1);
    CHECK_EQ(errno, EEXIST);
    /* a loop */
    CHECK_EQ(vfs_symlink(V, "/loop2", "/loop1"), 0);
    CHECK_EQ(vfs_symlink(V, "/loop1", "/loop2"), 0);
    CHECK_EQ(vfs_stat(V, "/loop1", &s), -1);
    CHECK_EQ(errno, ELOOP);
    /* a link to a host mount, and one out of it */
    CHECK_EQ(vfs_symlink(V, "/hosthome/user", "/opt/hu"), 0);
    CHECK_STREQ(fx_cat(V, "/opt/hu/doc.txt"), "host doc\n");
    teardown();
}

TEST(working_directory)
{
    setup();
    CHECK_STREQ(vfs_getcwd(V), "/");
    CHECK_EQ(vfs_chdir(V, "/opt/app/data"), 0);
    CHECK_STREQ(vfs_getcwd(V), "/opt/app/data");
    CHECK_STREQ(fx_cat(V, "a"), "A\n");
    CHECK_STREQ(fx_cat(V, "./sub/c"), "C\n");
    CHECK_STREQ(fx_cat(V, "../lib/libx.so"), "lib\n");
    CHECK_EQ(vfs_chdir(V, "sub"), 0);
    CHECK_STREQ(vfs_getcwd(V), "/opt/app/data/sub");
    CHECK_EQ(vfs_chdir(V, "../../../.."), 0);
    CHECK_STREQ(vfs_getcwd(V), "/");
    CHECK_EQ(vfs_chdir(V, ".."), 0);
    CHECK_STREQ(vfs_getcwd(V), "/");
    CHECK_EQ(vfs_chdir(V, "/lnk/abs"), 0);   /* through a link: the target's path */
    CHECK_STREQ(vfs_getcwd(V), "/opt/app/lib");
    CHECK_EQ(vfs_chdir(V, "/etc/passwd"), -1);
    CHECK_EQ(errno, ENOTDIR);
    CHECK_EQ(vfs_chdir(V, "/none"), -1);
    CHECK_EQ(errno, ENOENT);
    CHECK_EQ(vfs_set_cwd(V, "/opt//app/./bin"), 0);
    CHECK_STREQ(vfs_getcwd(V), "/opt/app/bin");
    CHECK_EQ(fx_put(V, "new", "n", 0), 0);
    CHECK_STREQ(fx_cat(V, "/opt/app/bin/new"), "n");
    teardown();
}

TEST(copy_up)
{
    setup();
    int fd = vfs_open(V, "/etc/motd", O_WRONLY | O_APPEND, 0);
    REQUIRE(fd >= 0);
    CHECK_EQ(write(fd, "more\n", 5), 5);
    close(fd);
    CHECK_STREQ(fx_cat(V, "/etc/motd"), "new motd\nmore\n");
    CHECK(host_exists("data/root/etc/motd"));
    /* the release is untouched */
    FILE *f = fopen(fxp(&F, "rel/port-root/etc/motd"), "r");
    char b[64] = "";
    if (f) { CHECK(fgets(b, sizeof b, f) != NULL); fclose(f); }
    CHECK_STREQ(b, "new motd\n");
    struct vfs_res r;
    CHECK_EQ(vfs_resolve(V, "/etc/motd", 0, &r), 0);
    CHECK(r.from_upper);
    CHECK_STREQ(r.origin, "/etc/motd");
    /* attributes are kept: the copy of /etc/passwd keeps gid 3 and mode 0644 */
    CHECK_EQ(fx_put(V, "/etc/passwd", "x\n", O_TRUNC), 0);
    struct vfs_stat s;
    CHECK_EQ(vfs_stat(V, "/etc/passwd", &s), 0);
    CHECK_EQ(s.gid, 3);
    CHECK_EQ(s.mode, S_IFREG | 0644);
    CHECK_EQ(s.size, 2);
    /* O_TRUNC: no content copied */
    CHECK_STREQ(fx_cat(V, "/etc/passwd"), "x\n");
    /* a new file deep below lower-only directories copies the directories up */
    CHECK_EQ(fx_put(V, "/opt/app/data/sub/new", "n\n", 0), 0);
    CHECK(host_exists("data/root/opt/app/data/sub/new"));
    CHECK_STREQ(fx_ls(V, "/opt/app/data/sub"), "c new");
    /* truncate copies up */
    CHECK_EQ(vfs_truncate(V, "/opt/app/data/a", 1), 0);
    CHECK_STREQ(fx_cat(V, "/opt/app/data/a"), "A");
    /* no stray temporaries */
    CHECK_STREQ(fx_ls(V, "/etc"), "hosts.conf motd passwd");
    teardown();
}

TEST(whiteout)
{
    setup();
    CHECK_EQ(vfs_unlink(V, "/opt/app/data/a"), 0);
    CHECK_STREQ(fx_ls(V, "/opt/app/data"), "b d sub");
    struct vfs_stat s;
    CHECK_EQ(vfs_stat(V, "/opt/app/data/a", &s), -1);
    CHECK_EQ(errno, ENOENT);
    CHECK_EQ(vfs_unlink(V, "/opt/app/data/a"), -1);
    CHECK_EQ(errno, ENOENT);
    /* recreate: an upper file over the whiteout */
    CHECK_EQ(fx_put(V, "/opt/app/data/a", "again\n", O_EXCL), 0);
    CHECK_STREQ(fx_cat(V, "/opt/app/data/a"), "again\n");
    CHECK_STREQ(fx_ls(V, "/opt/app/data"), "a b d sub");
    /* unlink of a copied-up file: whiteout, then the upper file */
    CHECK_EQ(fx_put(V, "/opt/app/data/b", "b2\n", O_TRUNC), 0);
    CHECK_EQ(vfs_unlink(V, "/opt/app/data/b"), 0);
    CHECK_STREQ(fx_ls(V, "/opt/app/data"), "a d sub");
    /* an upper-only file leaves no whiteout */
    CHECK_EQ(fx_put(V, "/opt/x", "x", 0), 0);
    CHECK_EQ(vfs_unlink(V, "/opt/x"), 0);
    CHECK(!host_exists("data/root/opt/x"));
    CHECK(!host_exists("data/root/opt/.wh.x"));
    CHECK_EQ(vfs_unlink(V, "/opt/app"), -1);
    teardown();
}

TEST(opaque_directory)
{
    setup();
    CHECK_EQ(vfs_rmdir(V, "/opt/app/data/sub"), -1);
    CHECK_EQ(errno, ENOTEMPTY);
    CHECK_EQ(vfs_unlink(V, "/opt/app/data/sub/c"), 0);
    CHECK_EQ(vfs_rmdir(V, "/opt/app/data/sub"), 0);
    CHECK_STREQ(fx_ls(V, "/opt/app/data"), "a b d");
    CHECK_EQ(vfs_mkdir(V, "/opt/app/data/sub", 0755), 0);
    CHECK_STREQ(fx_ls(V, "/opt/app/data/sub"), "");
    CHECK_EQ(fx_put(V, "/opt/app/data/sub/z", "z", 0), 0);
    CHECK_STREQ(fx_ls(V, "/opt/app/data/sub"), "z");
    CHECK_STREQ(fx_cat(V, "/opt/app/data/sub/c"), "<ERR>");
    /* a directory with lowers removed whole: rmdir after emptying, recreated empty */
    CHECK_EQ(vfs_mkdir(V, "/opt/app/data", 0755), -1);
    CHECK_EQ(errno, EEXIST);
    CHECK_EQ(vfs_rmdir(V, "/"), -1);
    CHECK_EQ(vfs_rmdir(V, "/tmp"), -1);
    CHECK_EQ(errno, EBUSY);
    teardown();
}

TEST(rename_files_and_directories)
{
    setup();
    /* a lower file */
    CHECK_EQ(vfs_rename(V, "/opt/app/data/a", "/opt/app/data/a2"), 0);
    CHECK_STREQ(fx_ls(V, "/opt/app/data"), "a2 b d sub");
    CHECK_STREQ(fx_cat(V, "/opt/app/data/a2"), "A\n");
    /* over an existing lower file */
    CHECK_EQ(vfs_rename(V, "/opt/app/data/a2", "/opt/app/data/b"), 0);
    CHECK_STREQ(fx_ls(V, "/opt/app/data"), "b d sub");
    CHECK_STREQ(fx_cat(V, "/opt/app/data/b"), "A\n");
    /* a directory with lower content */
    CHECK_EQ(vfs_rename(V, "/opt/app/data", "/opt/moved"), 0);
    CHECK_STREQ(fx_ls(V, "/opt/app"), "bin lib");
    CHECK_STREQ(fx_ls(V, "/opt/moved"), "b d sub");
    CHECK_STREQ(fx_cat(V, "/opt/moved/sub/c"), "C\n");
    CHECK_STREQ(fx_cat(V, "/opt/moved/d"), "D\n");
    /* and back over the old name (now a whiteout): nothing of the lower shows through */
    CHECK_EQ(vfs_unlink(V, "/opt/moved/d"), 0);
    CHECK_EQ(vfs_rename(V, "/opt/moved", "/opt/app/data"), 0);
    CHECK_STREQ(fx_ls(V, "/opt/app/data"), "b sub");
    CHECK_STREQ(fx_ls(V, "/opt/app/data/sub"), "c");
    /* errors */
    CHECK_EQ(vfs_rename(V, "/opt/app", "/opt/app/data/x"), -1);
    CHECK_EQ(errno, EINVAL);
    CHECK_EQ(vfs_rename(V, "/etc/motd", "/opt/app"), -1);
    CHECK_EQ(errno, EISDIR);
    CHECK_EQ(vfs_rename(V, "/opt/app", "/etc/motd"), -1);
    CHECK_EQ(errno, ENOTDIR);
    CHECK_EQ(vfs_rename(V, "/opt/app", "/usr"), -1);
    CHECK_EQ(errno, ENOTEMPTY);
    CHECK_EQ(vfs_rename(V, "/etc/motd", "/tmp/motd"), -1);
    CHECK_EQ(errno, EXDEV);
    CHECK_EQ(vfs_rename(V, "/none", "/x"), -1);
    CHECK_EQ(errno, ENOENT);
    /* hard links of upper files */
    CHECK_EQ(vfs_link(V, "/etc/motd", "/etc/motd2"), 0);
    CHECK_STREQ(fx_cat(V, "/etc/motd2"), "new motd\n");
    struct vfs_stat s1, s2;
    CHECK_EQ(vfs_stat(V, "/etc/motd", &s1), 0);
    CHECK_EQ(vfs_stat(V, "/etc/motd2", &s2), 0);
    CHECK_EQ(s1.ino, s2.ino);
    CHECK_EQ(s1.nlink, 2);
    CHECK_EQ(vfs_rename(V, "/etc/motd", "/etc/motd2"), 0);   /* same file: nothing happens */
    CHECK_STREQ(fx_ls(V, "/etc"), "hosts.conf motd motd2 passwd");
    teardown();
}

TEST(merged_readdir)
{
    setup();
    CHECK_STREQ(fx_ls(V, "/"), "dev etc hosthome lnk opt tmp usr var");
    CHECK_STREQ(fx_ls(V, "/var"), "plain");
    CHECK_STREQ(fx_ls(V, "/opt/app/bin"), "native prog");
    CHECK_EQ(fx_put(V, "/opt/app/bin/zz", "z", 0), 0);
    CHECK_STREQ(fx_ls(V, "/opt/app/bin"), "native prog zz");
    struct vfs_dir *d = vfs_opendir(V, "/opt/app/bin");
    REQUIRE(d);
    const struct vfs_dirent *e = vfs_readdir(d);
    REQUIRE(e);
    CHECK_STREQ(e->name, ".");
    e = vfs_readdir(d);
    CHECK_STREQ(e->name, "..");
    long pos = vfs_telldir(d);
    e = vfs_readdir(d);
    REQUIRE(e);
    char first[64];
    snprintf(first, sizeof first, "%s", e->name);
    vfs_seekdir(d, pos);
    e = vfs_readdir(d);
    CHECK_STREQ(e->name, first);
    int n = 0;
    vfs_rewinddir(d);
    while (vfs_readdir(d)) n++;
    CHECK_EQ(n, 5);
    vfs_closedir(d);
    CHECK(vfs_opendir(V, "/etc/motd") == NULL);
    CHECK_EQ(errno, ENOTDIR);
    /* types */
    d = vfs_opendir(V, "/lnk");
    REQUIRE(d);
    while ((e = vfs_readdir(d))) if (e->name[0] != '.') CHECK_EQ(e->type, VFS_T_LINK);
    vfs_closedir(d);
    teardown();
}

TEST(pinned_path)
{
    setup();
    CHECK_STREQ(fx_cat(V, "/opt/app/bin/native"), "pinned native\n");
    CHECK_EQ(fx_put(V, "/opt/app/bin/native", "overwritten", O_TRUNC), 0);
    CHECK_STREQ(fx_cat(V, "/opt/app/bin/native"), "pinned native\n");
    CHECK_EQ(vfs_unlink(V, "/opt/app/bin/native"), 0);
    CHECK_STREQ(fx_cat(V, "/opt/app/bin/native"), "pinned native\n");
    CHECK_EQ(vfs_chmod(V, "/opt/app/bin/native", 0600), 0);
    struct vfs_stat s;
    CHECK_EQ(vfs_stat(V, "/opt/app/bin/native", &s), 0);
    CHECK_EQ(s.mode & 07777, 0755);
    CHECK_EQ(vfs_rename(V, "/opt/app/data/a", "/opt/app/bin/native"), 0);
    CHECK_STREQ(fx_cat(V, "/opt/app/bin/native"), "pinned native\n");
    /* even a file someone put into the upper by hand does not hide it */
    fx_write(fxp(&F, "data/root/opt/app/bin/native"), "planted");
    CHECK_STREQ(fx_cat(V, "/opt/app/bin/native"), "pinned native\n");
    struct vfs_res r;
    CHECK_EQ(vfs_resolve(V, "/opt/app/bin/native", 0, &r), 0);
    CHECK(r.pinned);
    teardown();
}

TEST(host_and_plain_mounts)
{
    setup();
    CHECK_STREQ(fx_cat(V, "/hosthome/user/doc.txt"), "host doc\n");
    CHECK_EQ(fx_put(V, "/hosthome/user/new.txt", "made\n", 0), 0);
    CHECK(host_exists("hosthome/user/new.txt"));
    CHECK_STREQ(host_of("/hosthome/user/new.txt"), fxp(&F, "hosthome/user/new.txt"));
    /* ".." out of a host mount comes back to the guest's tree */
    CHECK_STREQ(fx_cat(V, "/hosthome/user/../../etc/motd"), "new motd\n");
    CHECK_STREQ(fx_ls(V, "/hosthome/user"), "doc.txt new.txt");
    /* plain */
    CHECK_STREQ(fx_cat(V, "/var/plain/existing"), "plain file\n");
    CHECK_EQ(vfs_mkdir(V, "/var/plain/d", 0700), 0);
    CHECK_EQ(fx_put(V, "/var/plain/d/f", "f", 0), 0);
    CHECK(host_exists("data/plain/d/f"));
    CHECK_EQ(vfs_rename(V, "/var/plain/d/f", "/var/plain/g"), 0);
    CHECK(host_exists("data/plain/g"));
    CHECK_EQ(vfs_unlink(V, "/var/plain/g"), 0);
    CHECK_EQ(vfs_rmdir(V, "/var/plain/d"), 0);
    CHECK_STREQ(fx_ls(V, "/var/plain"), "existing");
    /* file mount */
    CHECK_STREQ(fx_cat(V, "/etc/hosts.conf"), "hosts\n");
    CHECK_EQ(fx_put(V, "/etc/hosts.conf", "changed\n", O_TRUNC), 0);
    FILE *f = fopen(fxp(&F, "data/hosts.conf"), "r");
    char b[64] = "";
    if (f) { CHECK(fgets(b, sizeof b, f) != NULL); fclose(f); }
    CHECK_STREQ(b, "changed\n");
    CHECK_STREQ(fx_ls(V, "/etc"), "hosts.conf motd passwd");
    /* volatile */
    CHECK_EQ(fx_put(V, "/tmp/t", "t", 0), 0);
    CHECK(host_exists("run/tmp/t"));
    CHECK_STREQ(fx_ls(V, "/tmp"), "t");
    /* dev: left to the runtime, the guest path itself */
    struct vfs_res r;
    CHECK_EQ(vfs_resolve(V, "/dev/null", 0, &r), 0);
    CHECK_EQ(r.kind, VFS_DEV);
    CHECK_STREQ(r.host, "/dev/null");
    /* the host's device directories: a terminal's /dev/pts/N (here /dev/fd/0) */
    CHECK_EQ(vfs_resolve(V, "/dev/fd/0", 0, &r), 0);
    CHECK_STREQ(r.host, "/dev/fd/0");
    teardown();
}

TEST(stale_shadow)
{
    setup();
    /* the user's copy of a program, from the release's version */
    CHECK_EQ(fx_put(V, "/opt/app/bin/prog", "user\n", O_TRUNC), 0);
    CHECK_STREQ(fx_cat(V, "/opt/app/bin/prog"), "user\n");
    CHECK_EQ(vfs_unlink(V, "/usr/bin/tool"), 0);
    /* a data file's copy is never stale */
    CHECK_EQ(fx_put(V, "/opt/app/data/a", "mine\n", O_TRUNC), 0);
    vfs_free(V);
    /* a new release changes the programs and the data file */
    fx_write(fxp(&F, "rel/port-root/opt/app/bin/prog"), "native program v2\n");
    fx_write(fxp(&F, "rel/root/usr/bin/tool"), "tool v2\n");
    fx_write(fxp(&F, "rel/root/opt/app/data/a"), "A v2\n");
    fx_rm(F.idx);
    fx_release(&F, NULL);
    V = fx_open(&F, cf);
    REQUIRE(V);
    CHECK_STREQ(fx_cat(V, "/opt/app/bin/prog"), "native program v2\n");
    CHECK_STREQ(fx_cat(V, "/usr/bin/tool"), "tool v2\n");
    CHECK_STREQ(fx_ls(V, "/usr/bin"), "tool");
    CHECK_STREQ(fx_cat(V, "/opt/app/data/a"), "mine\n");
    /* a write under the new release copies its version up, in place of the stale copy */
    CHECK_EQ(fx_put(V, "/opt/app/bin/prog", "+\n", O_APPEND), 0);
    CHECK_STREQ(fx_cat(V, "/opt/app/bin/prog"), "native program v2\n+\n");
    vfs_free(V);
    V = fx_open(&F, cf);
    REQUIRE(V);
    CHECK_STREQ(fx_cat(V, "/opt/app/bin/prog"), "native program v2\n+\n");
    /* an unchanged release keeps the user's copy */
    teardown();
    setup();
    CHECK_EQ(fx_put(V, "/opt/app/bin/prog", "user\n", O_TRUNC), 0);
    vfs_free(V);
    fx_rm(F.idx);
    fx_release(&F, NULL);
    V = fx_open(&F, cf);
    CHECK_STREQ(fx_cat(V, "/opt/app/bin/prog"), "user\n");
    teardown();
}

TEST(stale_shadow_removed_and_recreated)
{
    setup();
    CHECK_EQ(fx_put(V, "/opt/app/bin/prog", "user\n", O_TRUNC), 0);
    vfs_free(V);
    fx_write(fxp(&F, "rel/port-root/opt/app/bin/prog"), "native program v2\n");
    fx_rm(F.idx);
    fx_release(&F, NULL);
    V = fx_open(&F, cf);
    REQUIRE(V);
    /* the new release's program is removed and made anew: the guest's new file shows,
       not the release's and not the stale copy's content */
    CHECK_EQ(vfs_unlink(V, "/opt/app/bin/prog"), 0);
    struct vfs_stat s;
    CHECK_EQ(vfs_stat(V, "/opt/app/bin/prog", &s), -1);
    CHECK_EQ(fx_put(V, "/opt/app/bin/prog", "new\n", O_EXCL), 0);
    CHECK_STREQ(fx_cat(V, "/opt/app/bin/prog"), "new\n");
    teardown();
}

TEST(copy_up_keeps_times)
{
    setup();
    vfs_free(V);
    struct timeval old[2] = {{1000000000, 0}, {1000000000, 0}};
    CHECK_EQ(utimes(fxp(&F, "rel/root/opt/app/data/a"), old), 0);
    fx_rm(F.idx);
    fx_release(&F, NULL);
    V = fx_open(&F, cf);
    REQUIRE(V);
    struct vfs_stat a, b;
    CHECK_EQ(vfs_stat(V, "/opt/app/data/a", &a), 0);
    CHECK_EQ((long)a.mtime, 1000000000L);
    CHECK_EQ(vfs_chmod(V, "/opt/app/data/a", 0600), 0);
    CHECK_EQ(vfs_stat(V, "/opt/app/data/a", &b), 0);
    CHECK_EQ((long)a.mtime, (long)b.mtime);
    teardown();
}

TEST(virtual_stat_round_trip)
{
    setup();
    CHECK_EQ(fx_put(V, "/opt/f", "f", 0), 0);
    struct vfs_stat s;
    CHECK_EQ(vfs_stat(V, "/opt/f", &s), 0);
    CHECK_EQ(s.uid, 1000);
    CHECK_EQ(s.mode, S_IFREG | 0644);
    CHECK_EQ(vfs_chmod(V, "/opt/f", 04711), 0);
    CHECK_EQ(vfs_chown(V, "/opt/f", 0, 9, 0), 0);
    CHECK_EQ(vfs_stat(V, "/opt/f", &s), 0);
    CHECK_EQ(s.mode, S_IFREG | 04711);
    CHECK_EQ(s.uid, 0);
    CHECK_EQ(s.gid, 9);
    struct stat hs;
    CHECK_EQ(lstat(fxp(&F, "data/root/opt/f"), &hs), 0);
    CHECK_EQ(hs.st_mode & 07777, 0711);   /* the host file stays usable */
    /* a mode without owner bits on the host keeps them; the guest sees its own */
    CHECK_EQ(vfs_chmod(V, "/opt/f", 0), 0);
    CHECK_EQ(vfs_stat(V, "/opt/f", &s), 0);
    CHECK_EQ(s.mode & 07777, 0);
    CHECK_STREQ(fx_cat(V, "/opt/f"), "f");
    /* chown of a lower file copies it up with the new owner */
    CHECK_EQ(vfs_chown(V, "/etc/passwd", 5, (uint32_t)-1, 0), 0);
    CHECK_EQ(vfs_stat(V, "/etc/passwd", &s), 0);
    CHECK_EQ(s.uid, 5);
    CHECK_EQ(s.gid, 3);
    /* directories */
    CHECK_EQ(vfs_chmod(V, "/opt/app/data", 0750), 0);
    CHECK_EQ(vfs_stat(V, "/opt/app/data", &s), 0);
    CHECK_EQ(s.mode, S_IFDIR | 0750);
    CHECK_STREQ(fx_ls(V, "/opt/app/data"), "a b d sub");
    /* new files take the credentials set */
    vfs_set_creds(V, 7, 8);
    CHECK_EQ(vfs_mkdir(V, "/opt/d7", 02755), 0);
    CHECK_EQ(vfs_stat(V, "/opt/d7", &s), 0);
    CHECK_EQ(s.uid, 7);
    CHECK_EQ(s.gid, 8);
    CHECK_EQ(s.mode, S_IFDIR | 02755);
    CHECK_EQ(vfs_utimes(V, "/etc/motd", 1000, 2000), 0);
    CHECK_EQ(vfs_stat(V, "/etc/motd", &s), 0);
    CHECK_EQ(s.mtime, 2000);
    CHECK_EQ(vfs_access(V, "/opt/app/bin/prog", X_OK), 0);
    CHECK_EQ(vfs_access(V, "/etc/motd", X_OK), -1);
    CHECK_EQ(vfs_mkfifo(V, "/opt/fifo", 0600), 0);
    CHECK_EQ(vfs_lstat(V, "/opt/fifo", &s), 0);
    CHECK(S_ISFIFO(s.mode));
    teardown();
}

TEST(meta_round_trip)
{
    setup();
    fx_write(fxp(&F, "m"), "");
    struct vfs_meta m = {.have = 1, .uid = 1, .gid = 2, .mode = 04755, .have_origin = 1};
    for (int i = 0; i < 32; i++) m.origin_sha[i] = (uint8_t)(i * 7);
    snprintf(m.origin_path, sizeof m.origin_path, "/a path/with spaces=and p=signs");
    CHECK_EQ(vfs_meta_set(fxp(&F, "m"), &m), 0);
    struct vfs_meta g;
    CHECK_EQ(vfs_meta_get(fxp(&F, "m"), &g), 1);
    CHECK_EQ(g.uid, 1);
    CHECK_EQ(g.gid, 2);
    CHECK_EQ(g.mode, 04755);
    CHECK(g.have_origin);
    CHECK(!memcmp(g.origin_sha, m.origin_sha, 32));
    CHECK_STREQ(g.origin_path, m.origin_path);
    fx_write(fxp(&F, "n"), "");
    CHECK_EQ(vfs_meta_get(fxp(&F, "n"), &g), 0);
    teardown();
}

TEST(reserved_name_escaping)
{
    setup();
    CHECK_EQ(fx_put(V, "/opt/.wh.secret", "1", 0), 0);
    CHECK_EQ(fx_put(V, "/opt/.gvx~41", "2", 0), 0);
    CHECK_EQ(fx_put(V, "/opt/.wh..opq", "3", 0), 0);
    CHECK_STREQ(fx_ls(V, "/opt"), ".gvx~41 .wh..opq .wh.secret app");
    CHECK_STREQ(fx_cat(V, "/opt/.wh.secret"), "1");
    CHECK_STREQ(fx_cat(V, "/opt/.gvx~41"), "2");
    CHECK_STREQ(fx_cat(V, "/opt/.wh..opq"), "3");
    /* the upper directory must not have become opaque */
    CHECK_STREQ(fx_cat(V, "/opt/app/data/a"), "A\n");
    /* a file named like an escaped name, and whiteouts of odd names */
    CHECK_EQ(fx_put(V, "/opt/app/data/~x", "t", 0), 0);
    CHECK_EQ(vfs_unlink(V, "/opt/app/data/~x"), 0);
    CHECK_EQ(vfs_unlink(V, "/opt/app/data/a"), 0);
    CHECK_STREQ(fx_ls(V, "/opt/app/data"), "b d sub");
    CHECK_EQ(vfs_unlink(V, "/opt/.wh.secret"), 0);
    CHECK_STREQ(fx_ls(V, "/opt"), ".gvx~41 .wh..opq app");
    /* the disk escape rule for case-insensitive hosts */
    fx_write(fxp(&F, "esc/Abc"), "1");
    fx_write(fxp(&F, "esc/abc"), "2");
    fx_write(fxp(&F, "esc/.wh.x"), "3");
    /* (where the host folds case itself, as macOS does by default, the two names above
       are one file: there is nothing to tell apart, and only the reserved name is escaped) */
    int folds = host_exists("esc/ABC");
    CHECK_EQ(vfs_disk_escape_tree(fxp(&F, "esc")), folds ? 1 : 2);
    CHECK(host_exists("esc/Abc"));
    if (!folds) CHECK(!host_exists("esc/abc"));
    CHECK(!host_exists("esc/.wh.x"));
    char out[64];
    CHECK(vfs_name_decode(".gvx~616263", out, sizeof out));
    CHECK_STREQ(out, "abc");
    CHECK(!vfs_name_decode(".gvx~6", out, sizeof out));
    CHECK(!vfs_name_decode(".gvx~2f", out, sizeof out));   /* never a '/' */
    teardown();
}

TEST(case_distinct_names)
{
    setup();
    CHECK_EQ(fx_put(V, "/opt/Name", "upper", 0), 0);
    CHECK_EQ(fx_put(V, "/opt/name", "lower", 0), 0);
    CHECK_STREQ(fx_cat(V, "/opt/Name"), "upper");
    CHECK_STREQ(fx_cat(V, "/opt/name"), "lower");
    CHECK_STREQ(fx_ls(V, "/opt"), "Name app name");
    CHECK_STREQ(fx_cat(V, "/opt/NAME"), "<ERR>");
    /* a name differing in case from a lower one */
    CHECK_EQ(fx_put(V, "/etc/MOTD", "caps", 0), 0);
    CHECK_STREQ(fx_cat(V, "/etc/motd"), "new motd\n");
    CHECK_STREQ(fx_cat(V, "/etc/MOTD"), "caps");
    CHECK_EQ(vfs_unlink(V, "/opt/Name"), 0);
    CHECK_STREQ(fx_cat(V, "/opt/name"), "lower");
    CHECK_EQ(vfs_rename(V, "/opt/name", "/opt/NAME"), 0);
    CHECK_STREQ(fx_ls(V, "/opt"), "NAME app");
    CHECK_EQ(vfs_mkdir(V, "/opt/D", 0755), 0);
    CHECK_EQ(vfs_mkdir(V, "/opt/d", 0755), 0);
    CHECK_EQ(fx_put(V, "/opt/d/x", "x", 0), 0);
    CHECK_STREQ(fx_ls(V, "/opt/D"), "");
    CHECK_STREQ(fx_ls(V, "/opt/d"), "x");
    if (cf == VFS_CASEFOLD_ON) {
        CHECK(vfs_casefold_active(V));
        /* on disk: one of each pair is escaped */
        int esc = 0;
        DIR *d = opendir(fxp(&F, "data/root/opt"));
        struct dirent *de;
        while (d && (de = readdir(d))) if (!strncmp(de->d_name, ".gvx~", 5)) esc++;
        if (d) closedir(d);
        CHECK_EQ(esc, 1);
    }
    teardown();
}

/* two processes racing: on copy-up of the same file, and on create/unlink of one name */
TEST(racing_processes)
{
    setup();
    for (int round = 0; round < 20; round++) {
        char p[64];
        snprintf(p, sizeof p, "/opt/app/data/sub/c");
        pid_t kids[2];
        for (int k = 0; k < 2; k++) {
            kids[k] = fork();
            if (kids[k] == 0) {
                struct vfs *w = fx_open(&F, cf);
                int fd = vfs_open(w, p, O_RDWR, 0);
                int ok = fd >= 0;
                if (fd >= 0) close(fd);
                char n[64];
                snprintf(n, sizeof n, "/opt/race%d", round);
                for (int i = 0; i < 50; i++) {
                    if (k == 0) { int f = vfs_open(w, n, O_WRONLY | O_CREAT, 0644); if (f >= 0) close(f); }
                    else vfs_unlink(w, n);
                }
                vfs_free(w);
                _exit(ok ? 0 : 1);
            }
        }
        for (int k = 0; k < 2; k++) {
            int st = 0;
            waitpid(kids[k], &st, 0);
            CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
        }
        CHECK_STREQ(fx_cat(V, p), "C\n");
        CHECK_STREQ(fx_ls(V, "/opt/app/data/sub"), "c");
        char n[64];
        snprintf(n, sizeof n, "/opt/race%d", round);
        struct vfs_stat s;
        int there = vfs_stat(V, n, &s) == 0;
        vfs_unlink(V, n);
        (void)there;
    }
    /* no temporaries left behind */
    CHECK_STREQ(fx_ls(V, "/opt"), "app");
    DIR *d = opendir(fxp(&F, "data/root/opt/app/data/sub"));
    struct dirent *de;
    int tmp = 0;
    while (d && (de = readdir(d))) if (!strncmp(de->d_name, ".gvx~t.", 7)) tmp++;
    if (d) closedir(d);
    CHECK_EQ(tmp, 0);
    teardown();
}

static void run_all(void)
{
    RUN(index_build_and_lookup);
    RUN(index_rejects_reserved_names);
    RUN(read_through_lowers);
    RUN(symlinks);
    RUN(working_directory);
    RUN(copy_up);
    RUN(whiteout);
    RUN(opaque_directory);
    RUN(rename_files_and_directories);
    RUN(merged_readdir);
    RUN(pinned_path);
    RUN(host_and_plain_mounts);
    RUN(stale_shadow);
    RUN(stale_shadow_removed_and_recreated);
    RUN(copy_up_keeps_times);
    RUN(virtual_stat_round_trip);
    RUN(meta_round_trip);
    RUN(reserved_name_escaping);
    RUN(case_distinct_names);
    RUN(racing_processes);
}

int main(void)
{
    cf = VFS_CASEFOLD_OFF;
    run_all();
    cf = VFS_CASEFOLD_ON;
    fprintf(stderr, "-- casefold on\n");
    run_all();
    return harness_done();
}
