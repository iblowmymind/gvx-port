/* test_release.c - gvxctl's releases and backups (gvxctl/release.c).
 *
 * Small releases are made here the way build.sh makes a real one (layers, an index from
 * them, the manifest of the index, release.sha256 by gvxidx sums), then checked, damaged,
 * added to an install, switched between and removed, and the install's config/ and data/
 * backed up and restored with the VFS's extended attributes.  The session lock is held
 * the way a running session holds it (flock on run/session.lock).
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif
#include "harness.h"
#include "gvxctl.h"
#include "vfs.h"
#include "vfs_internal.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#ifndef GVXIDX_BIN
#define GVXIDX_BIN "build/make/bin/gvxidx"
#endif

static char base[1024];

static void mkdirs(const char *p)
{
    char d[2048];
    snprintf(d, sizeof d, "%s", p);
    for (char *s = d + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(d, 0755); *s = '/'; }
    mkdir(d, 0755);
}
static void put(const char *path, const char *text, mode_t mode)
{
    char d[2048];
    snprintf(d, sizeof d, "%s", path);
    *strrchr(d, '/') = 0;
    mkdirs(d);
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); exit(2); }
    fputs(text, f);
    fclose(f);
    chmod(path, mode);
}
static char *get(const char *path)
{
    static char b[4096];
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    size_t n = fread(b, 1, sizeof b - 1, f);
    b[n] = 0;
    fclose(f);
    return b;
}
static int sh(const char *fmt, const char *a, const char *b)
{
    char c[4096];
    snprintf(c, sizeof c, fmt, a, b);
    return system(c);
}
static int exists(const char *p) { struct stat st; return lstat(p, &st) == 0; }

/* <dist>/release/<id>: a release for platform */
static void make_release(const char *dist, const char *id, const char *platform, const char *motd)
{
    char r[2048], p[2048], q[2048];
    snprintf(r, sizeof r, "%s/release/%s", dist, id);
    snprintf(p, sizeof p, "%s/root/opt/XSoft/a.txt", r); put(p, "a file of the release\n", 0644);
    snprintf(p, sizeof p, "%s/root/opt/XSoft/bin/prog", r); put(p, "#!/bin/sh\necho prog\n", 0755);
    snprintf(p, sizeof p, "%s/root/opt/XSoft/a.link", r);
    if (symlink("a.txt", p) < 0) perror("symlink");
    struct timeval old[2] = {{924739200, 0}, {924739200, 0}};
    lutimes(p, old);
    snprintf(p, sizeof p, "%s/port-root/etc/motd", r); put(p, motd, 0644);
    snprintf(p, sizeof p, "%s/port-services/bin/gvxctl", r); put(p, "(the program)\n", 0755);
    snprintf(p, sizeof p, "%s/native-cache/exec", r); mkdirs(p);
    snprintf(p, sizeof p, "%s/release.info", r); put(p, "RELEASE_VERSION=1.0\n", 0644);
    struct vfs_build_layer l[2];
    char d0[2048], d1[2048], err[512];
    snprintf(d0, sizeof d0, "%s/root", r);
    snprintf(d1, sizeof d1, "%s/port-root", r);
    l[0].name = "root"; l[0].dir = d0;
    l[1].name = "port-root"; l[1].dir = d1;
    snprintf(p, sizeof p, "%s/vfs-nosds.idx", r);
    if (vfs_idx_build(p, l, 2, NULL, err, sizeof err) < 0) { fprintf(stderr, "%s\n", err); exit(2); }
    struct vfs_idx *ix = vfs_idx_open(p);
    char head[512];
    snprintf(head, sizeof head, "  \"release\": \"%s\",\n  \"version\": \"%.20s\",\n  \"platform\": \"%s\",\n", id, id, platform);
    snprintf(q, sizeof q, "%s/manifest.json", r);
    if (!ix || vfs_idx_manifest(ix, q, head) < 0) { perror(q); exit(2); }
    vfs_idx_close(ix);
    if (sh(GVXIDX_BIN " sums '%s' '%s/release.sha256'", r, r) != 0) { fprintf(stderr, "gvxidx sums failed\n"); exit(2); }
}

static int verify(const char *dist, const char *id)
{
    char r[2048], s[2048], vid[256], plat[64];
    snprintf(r, sizeof r, "%s/release/%s", dist, id);
    snprintf(s, sizeof s, "%s/verify.json", base);
    return gvx_release_verify(r, s, vid, sizeof vid, plat, sizeof plat);
}

static int release(const char *home, int n, ...)
{
    char *argv[16];
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < n; i++) argv[i] = va_arg(ap, char *);
    va_end(ap);
    argv[n] = NULL;
    return gvx_cmd_release(n, argv, home);
}

TEST(verify_good_release)
{
    char dist[2048], r[2048], vid[256], plat[64], s[2048];
    snprintf(dist, sizeof dist, "%s/good", base);
    make_release(dist, "1.0-test", gvx_host_platform(), "one\n");
    snprintf(r, sizeof r, "%s/release/1.0-test", dist);
    snprintf(s, sizeof s, "%s/v.json", base);
    CHECK_EQ(gvx_release_verify(r, s, vid, sizeof vid, plat, sizeof plat), 0);
    CHECK_STREQ(vid, "1.0-test");
    CHECK_STREQ(plat, gvx_host_platform());
    CHECK(!exists(s));
}

TEST(verify_finds_damage)
{
    char dist[2048], p[2048];
    snprintf(dist, sizeof dist, "%s/bad", base);
    make_release(dist, "1.0-test", gvx_host_platform(), "one\n");
    REQUIRE(verify(dist, "1.0-test") == 0);
    /* a layer file changed, size kept */
    snprintf(p, sizeof p, "%s/release/1.0-test/root/opt/XSoft/a.txt", dist);
    put(p, "A file of the release\n", 0644);
    CHECK(verify(dist, "1.0-test") > 0);
    put(p, "a file of the release\n", 0644);
    CHECK_EQ(verify(dist, "1.0-test"), 0);
    /* a file of port-services changed (not in an index: release.sha256) */
    snprintf(p, sizeof p, "%s/release/1.0-test/port-services/bin/gvxctl", dist);
    put(p, "(another program)\n", 0755);
    CHECK(verify(dist, "1.0-test") > 0);
    put(p, "(the program)\n", 0755);
    /* a file that is not part of the release */
    snprintf(p, sizeof p, "%s/release/1.0-test/port-services/bin/extra", dist);
    put(p, "x\n", 0755);
    CHECK(verify(dist, "1.0-test") > 0);
    unlink(p);
    /* a file missing */
    snprintf(p, sizeof p, "%s/release/1.0-test/release.info", dist);
    unlink(p);
    CHECK(verify(dist, "1.0-test") > 0);
    put(p, "RELEASE_VERSION=1.0\n", 0644);
    /* a symbolic link pointing elsewhere */
    snprintf(p, sizeof p, "%s/release/1.0-test/root/opt/XSoft/a.link", dist);
    unlink(p);
    if (symlink("bin/prog", p) < 0) perror("symlink");
    CHECK(verify(dist, "1.0-test") > 0);
    unlink(p);
    if (symlink("a.txt", p) < 0) perror("symlink");
    /* the manifest not the index's */
    snprintf(p, sizeof p, "%s/release/1.0-test/manifest.json", dist);
    char *m = strdup(get(p));
    char *k = strstr(m, "\"mode\": \"0644\"");
    REQUIRE(k);
    k[11] = '6';
    put(p, m, 0644);
    CHECK(verify(dist, "1.0-test") > 0);
    k[11] = '4';
    put(p, m, 0644);
    free(m);
    CHECK_EQ(verify(dist, "1.0-test"), 0);
}

TEST(add_use_remove)
{
    char d1[2048], d2[2048], dx[2048], dp[2048], home[2048], p[2048], t[2048];
    snprintf(d1, sizeof d1, "%s/dist1", base);
    snprintf(d2, sizeof d2, "%s/dist2", base);
    snprintf(dx, sizeof dx, "%s/distx", base);
    snprintf(dp, sizeof dp, "%s/distp", base);
    snprintf(home, sizeof home, "%s/home", base);
    make_release(d1, "1.0-test", gvx_host_platform(), "one\n");
    make_release(d2, "2.0-test", gvx_host_platform(), "two\n");
    make_release(dp, "3.0-test", "solaris-sparc", "other\n");
    unsetenv("GVX_HOME");
    /* the first release makes the install */
    REQUIRE(release(NULL, 12, "add", d1, "--prefix", home, "--yes", "--sds", "yes", "--standalone", "no", "--path", "no",
                    "--no-license") == 0);
    snprintf(p, sizeof p, "%s/config/gvx-port.toml", home);
    struct gvx_cfg c;
    char err[256];
    CHECK_EQ(gvx_cfg_load(&c, p, err, sizeof err), 0);
    CHECK_EQ(c.sds, 1);
    CHECK_EQ(c.standalone, 0);
    snprintf(p, sizeof p, "%s/releases/current", home);
    ssize_t l = readlink(p, t, sizeof t - 1);
    REQUIRE(l > 0);
    t[l] = 0;
    CHECK_STREQ(t, "1.0-test");
    snprintf(p, sizeof p, "%s/bin/gvxctl", home);
    l = readlink(p, t, sizeof t - 1);
    REQUIRE(l > 0);
    t[l] = 0;
    CHECK_STREQ(t, "../releases/current/port-services/bin/gvxctl");
    snprintf(p, sizeof p, "%s/bin/startgvx", home);
    CHECK(exists(p));
    static const char *const dirs[] = {"data", "run", "logs", "backups"};
    for (int i = 0; i < 4; i++) {
        snprintf(p, sizeof p, "%s/%s", home, dirs[i]);
        CHECK(exists(p));
    }
    /* the release is read-only, and still verifies */
    struct stat st;
    snprintf(p, sizeof p, "%s/releases/1.0-test", home);
    REQUIRE(stat(p, &st) == 0);
    CHECK((st.st_mode & 0222) == 0);
    snprintf(p, sizeof p, "%s/releases/1.0-test/port-root/etc/motd", home);
    REQUIRE(stat(p, &st) == 0);
    CHECK((st.st_mode & 0222) == 0);
    /* nothing of it is newer than in the source (the links included) */
    struct stat a, b;
    snprintf(p, sizeof p, "%s/releases/1.0-test/root/opt/XSoft/a.link", home);
    snprintf(t, sizeof t, "%s/release/1.0-test/root/opt/XSoft/a.link", d1);
    REQUIRE(lstat(p, &a) == 0 && lstat(t, &b) == 0);
    CHECK_EQ(a.st_mtime, b.st_mtime);
    snprintf(p, sizeof p, "%s/releases/1.0-test/port-root/etc/motd", home);
    snprintf(t, sizeof t, "%s/release/1.0-test/port-root/etc/motd", d1);
    REQUIRE(lstat(p, &a) == 0 && lstat(t, &b) == 0);
    CHECK_EQ(a.st_mtime, b.st_mtime);
    snprintf(p, sizeof p, "%s/releases/1.0-test", home);
    snprintf(t, sizeof t, "%s/v2.json", base);
    char vid[256], plat[64];
    CHECK_EQ(gvx_release_verify(p, t, vid, sizeof vid, plat, sizeof plat), 0);
    /* the same release again: nothing to do */
    CHECK_EQ(release(home, 2, "add", d1), 0);
    /* a second release is added, not used */
    CHECK_EQ(release(home, 2, "add", d2), 0);
    snprintf(p, sizeof p, "%s/releases/current", home);
    l = readlink(p, t, sizeof t - 1);
    t[l > 0 ? l : 0] = 0;
    CHECK_STREQ(t, "1.0-test");
    CHECK_EQ(release(home, 1, "list"), 0);
    /* another platform's release, a damaged one: refused, nothing left behind */
    CHECK(release(home, 2, "add", dp) != 0);
    snprintf(p, sizeof p, "%s/releases/3.0-test", home);
    CHECK(!exists(p));
    make_release(dx, "4.0-test", gvx_host_platform(), "four\n");
    snprintf(p, sizeof p, "%s/release/4.0-test/port-root/etc/motd", dx);
    put(p, "FOUR\n", 0644);
    CHECK(release(home, 2, "add", dx) != 0);
    snprintf(p, sizeof p, "%s/releases/4.0-test", home);
    CHECK(!exists(p));
    snprintf(p, sizeof p, "%s/releases/4.0-test.partial", home);
    CHECK(!exists(p));
    /* use: the other release is current; config/ and data/ untouched */
    snprintf(p, sizeof p, "%s/data/mine", home);
    put(p, "user data\n", 0644);
    CHECK_EQ(release(home, 2, "use", "2.0-test"), 0);
    snprintf(p, sizeof p, "%s/releases/current", home);
    l = readlink(p, t, sizeof t - 1);
    t[l > 0 ? l : 0] = 0;
    CHECK_STREQ(t, "2.0-test");
    snprintf(p, sizeof p, "%s/data/mine", home);
    CHECK_STREQ(get(p), "user data\n");
    CHECK(release(home, 2, "use", "9.9-none") != 0);
    CHECK(release(home, 2, "use", "../x") != 0);
    /* remove: never the current release */
    CHECK(release(home, 2, "remove", "2.0-test") != 0);
    CHECK_EQ(release(home, 2, "remove", "1.0-test"), 0);
    snprintf(p, sizeof p, "%s/releases/1.0-test", home);
    CHECK(!exists(p));
    /* a running session (the session lock held) blocks use and remove */
    CHECK_EQ(release(home, 2, "add", d1), 0);
    snprintf(p, sizeof p, "%s/run/session.lock", home);
    int fd = open(p, O_RDWR | O_CREAT, 0644);
    REQUIRE(fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0);
    CHECK(release(home, 2, "use", "1.0-test") != 0);
    CHECK(release(home, 2, "remove", "1.0-test") != 0);
    snprintf(p, sizeof p, "%s/releases/1.0-test", home);
    CHECK(exists(p));
    snprintf(p, sizeof p, "%s/releases/current", home);
    l = readlink(p, t, sizeof t - 1);
    t[l > 0 ? l : 0] = 0;
    CHECK_STREQ(t, "2.0-test");
    close(fd);
    /* and when it has stopped, the switch back works */
    CHECK_EQ(release(home, 2, "use", "1.0-test"), 0);
    l = readlink(p, t, sizeof t - 1);
    t[l > 0 ? l : 0] = 0;
    CHECK_STREQ(t, "1.0-test");
    CHECK_EQ(release(home, 2, "remove", "2.0-test"), 0);
}

TEST(backup_round_trip)
{
    char home[2048], p[2048], b[2048];
    snprintf(home, sizeof home, "%s/bhome", base);
    snprintf(p, sizeof p, "%s/config/gvx-port.toml", home);
    put(p, "[session]\nsds = true\n", 0644);
    snprintf(p, sizeof p, "%s/data/root/opt/XSoft/f", home);
    put(p, "copied up\n", 0644);
    REQUIRE(vfs_xattr_probe(base));
    struct vfs_meta m = {.have = 1, .uid = 26784, .gid = 1, .mode = 04755, .have_origin = 1};
    memset(m.origin_sha, 0xab, 32);
    snprintf(m.origin_path, sizeof m.origin_path, "/opt/XSoft/f");
    REQUIRE(vfs_meta_set(p, &m) == 0);
    /* files and directories whose owner may not read them (guest modes on host files) */
    char lk[2048], ld[2048], lf[2048];
    snprintf(lk, sizeof lk, "%s/data/sds/.lockfile", home);
    put(lk, "lock\n", 0644);
    REQUIRE(chmod(lk, 0054) == 0);
    snprintf(ld, sizeof ld, "%s/data/closed", home);
    snprintf(lf, sizeof lf, "%s/inside", ld);
    put(lf, "inside\n", 0644);
    REQUIRE(chmod(ld, 0311) == 0);
    char *av[] = {"create", "first", NULL};
    REQUIRE(gvx_cmd_backup(2, av, home, "1.0-test") == 0);
    struct stat ls;
    CHECK(lstat(lk, &ls) == 0 && (ls.st_mode & 07777) == 0054);
    CHECK(lstat(ld, &ls) == 0 && (ls.st_mode & 07777) == 0311);
    snprintf(b, sizeof b, "%s/backups", home);
    DIR *d = opendir(b);
    struct dirent *e;
    char name[512] = "";
    int n = 0;
    while (d && (e = readdir(d)))
        if (strstr(e->d_name, "-1.0-test-first.tar.gz")) { snprintf(name, sizeof name, "%s", e->d_name); n++; }
    if (d) closedir(d);
    CHECK_EQ(n, 1);
    char *lv[] = {"list", NULL};
    CHECK_EQ(gvx_cmd_backup(1, lv, home, "1.0-test"), 0);
    /* changes after the backup */
    put(p, "changed\n", 0644);
    snprintf(b, sizeof b, "%s/data/new", home);
    put(b, "new\n", 0644);
    snprintf(b, sizeof b, "%s/config/gvx-port.toml", home);
    put(b, "[session]\nsds = false\n", 0644);
    /* a running session blocks backups and restores */
    snprintf(b, sizeof b, "%s/run/session.lock", home);
    mkdirs(strcat(strcpy((char[2048]){0}, home), "/run"));
    int fd = open(b, O_RDWR | O_CREAT, 0644);
    REQUIRE(fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0);
    char *rv[] = {"restore", name, NULL};
    CHECK(gvx_cmd_backup(2, rv, home, "1.0-test") != 0);
    CHECK(gvx_cmd_backup(1, av, home, "1.0-test") != 0);
    close(fd);
    REQUIRE(gvx_cmd_backup(2, rv, home, "1.0-test") == 0);
    CHECK_STREQ(get(p), "copied up\n");
    struct vfs_meta g;
    REQUIRE(vfs_meta_get(p, &g));
    CHECK_EQ(g.uid, 26784);
    CHECK_EQ(g.mode, 04755);
    CHECK(g.have_origin && !memcmp(g.origin_sha, m.origin_sha, 32));
    CHECK_STREQ(g.origin_path, "/opt/XSoft/f");
    snprintf(b, sizeof b, "%s/data/new", home);
    CHECK(!exists(b));
    CHECK(lstat(lk, &ls) == 0 && (ls.st_mode & 07777) == 0054);
    CHECK(lstat(ld, &ls) == 0 && (ls.st_mode & 07777) == 0311);
    REQUIRE(chmod(lk, 0644) == 0 && chmod(ld, 0755) == 0);
    CHECK_STREQ(get(lk), "lock\n");
    CHECK_STREQ(get(lf), "inside\n");
    snprintf(b, sizeof b, "%s/config/gvx-port.toml", home);
    CHECK_STREQ(get(b), "[session]\nsds = true\n");
    /* what the restore replaced is kept */
    snprintf(b, sizeof b, "%s/backups", home);
    d = opendir(b);
    char keep[512] = "";
    while (d && (e = readdir(d)))
        if (!strncmp(e->d_name, "pre-restore-", 12)) snprintf(keep, sizeof keep, "%s", e->d_name);
    if (d) closedir(d);
    REQUIRE(*keep);
    snprintf(b, sizeof b, "%s/backups/%s/data/new", home, keep);
    CHECK_STREQ(get(b), "new\n");
    /* not a backup: nothing changes */
    snprintf(b, sizeof b, "%s/backups/broken.tar.gz", home);
    put(b, "not a tar file\n", 0644);
    char *bv[] = {"restore", "broken", NULL};
    CHECK(gvx_cmd_backup(2, bv, home, "1.0-test") != 0);
    CHECK_STREQ(get(p), "copied up\n");
}

int main(void)
{
    const char *t = getenv("TMPDIR");
    snprintf(base, sizeof base, "%s/gvxrel.XXXXXX", t && *t ? t : ".");
    if (!mkdtemp(base)) { perror("mkdtemp"); return 2; }
    RUN(verify_good_release);
    RUN(verify_finds_damage);
    RUN(add_use_remove);
    RUN(backup_round_trip);
    char c[1200];
    snprintf(c, sizeof c, "chmod -R u+rwx '%s' && rm -rf '%s'", base, base);
    if (!harness_failed_tests && system(c) != 0) fprintf(stderr, "cannot remove %s\n", base);
    return harness_done();
}
