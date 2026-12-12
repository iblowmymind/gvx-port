/* test_exec.c - the install layout and program execution for guests (vfs/layout.c,
 * vfs/exec.c): mount table, session string, and the exec decision table of the plan's
 * section 5 over fixture files. */
#include "harness.h"
#include "layout_fixture.h"
#include "exec.h"

static struct lfix F;

TEST(layout_session_roundtrip)
{
    char s[600];
    gvx_layout_session(&F.L, s, sizeof s);
    CHECK_STREQ(s, "r1:sds:/nonexistent-home");
    setenv("GVX_HOME", F.home, 1);
    setenv("GVX_SESSION", s, 1);
    struct gvx_layout L2;
    CHECK_EQ(gvx_layout_from_env(&L2), 1);
    CHECK_STREQ(L2.release, F.L.release);
    CHECK_EQ(L2.sds, 1);
    CHECK_STREQ(L2.host_home, "/nonexistent-home");
    setenv("GVX_SESSION", "r1:bogus:/x", 1);
    CHECK_EQ(gvx_layout_from_env(&L2), -1);
    setenv("GVX_SESSION", "nocolon", 1);
    CHECK_EQ(gvx_layout_from_env(&L2), -1);
    unsetenv("GVX_SESSION");
    CHECK_EQ(gvx_layout_from_env(&L2), 0);
    unsetenv("GVX_HOME");
    struct gvx_layout L3;
    CHECK(gvx_layout_init(&L3, "relative", "r1", 1, NULL) < 0);
    CHECK(gvx_layout_init(&L3, "/x", "a/b", 1, NULL) < 0);
}

TEST(layout_session_vfs_settings)
{
    /* [vfs] casefold and host_paths travel in GVX_SESSION */
    struct gvx_layout L, L2;
    CHECK_EQ(gvx_layout_init(&L, F.home, "r1", 0, "/nonexistent-home"), 0);
    L.casefold = VFS_CASEFOLD_OFF;
    int n0 = L.nmounts;
    CHECK_EQ(gvx_layout_add_host(&L, "/srv/shared"), 0);
    CHECK_EQ(gvx_layout_add_host(&L, "/nonexistent-home/sub"), 0);   /* covered: nothing added */
    CHECK_EQ(gvx_layout_add_host(&L, "relative"), -1);
    CHECK_EQ(L.nmounts, n0 + 1);
    char s[1200];
    gvx_layout_session(&L, s, sizeof s);
    CHECK_STREQ(s, "r1:nosds/off:/nonexistent-home\n/srv/shared");
    setenv("GVX_HOME", F.home, 1);
    setenv("GVX_SESSION", s, 1);
    CHECK_EQ(gvx_layout_from_env(&L2), 1);
    CHECK_EQ(L2.casefold, VFS_CASEFOLD_OFF);
    CHECK_EQ(L2.nmounts, L.nmounts);
    CHECK_STREQ(L2.mounts[L2.nmounts - 1].guest, "/srv/shared");
    CHECK_EQ(L2.mounts[L2.nmounts - 1].kind, VFS_HOST);
    CHECK_STREQ(L2.host_home, "/nonexistent-home");
    setenv("GVX_SESSION", "r1:sds/maybe:/x", 1);
    CHECK_EQ(gvx_layout_from_env(&L2), -1);
    setenv("GVX_SESSION", "r1:sds/on:/x", 1);
    CHECK_EQ(gvx_layout_from_env(&L2), 1);
    CHECK_EQ(L2.casefold, VFS_CASEFOLD_ON);
    unsetenv("GVX_SESSION");
    unsetenv("GVX_HOME");
}

TEST(layout_mounts)
{
    struct vfs *v = gvx_layout_vfs(&F.L, 1000, 1000);
    REQUIRE(v);
    struct vfs_res r;
    char want[1200];
    /* /tmp and /var/tmp: run/tmp */
    REQUIRE(fx_put(v, "/tmp/a", "x", O_TRUNC) == 0);
    CHECK_STREQ(fx_cat(v, "/var/tmp/a"), "x");
    REQUIRE(vfs_resolve(v, "/tmp/a", 0, &r) == 0);
    snprintf(want, sizeof want, "%s/run/tmp/a", F.home);
    CHECK_STREQ(r.host, want);
    /* the NS volume: data/ns, plain; there is none until GlobalView makes it */
    struct vfs_stat vs;
    CHECK_EQ(vfs_stat(v, "/opt/XSoft/GVX/system/ns", &vs), -1);
    CHECK_EQ(errno, ENOENT);
    REQUIRE(vfs_mkdir(v, "/opt/XSoft/GVX/system/ns", 0771) == 0);
    REQUIRE(vfs_mkdir(v, "/opt/XSoft/GVX/system/ns/X.D", 0755) == 0);
    snprintf(want, sizeof want, "%s/data/ns/X.D", F.home);
    struct stat st;
    CHECK(stat(want, &st) == 0 && S_ISDIR(st.st_mode));
    /* misc: volatile, in run */
    REQUIRE(fx_put(v, "/opt/XSoft/GVX/misc/XWSStatus", "up", O_TRUNC) == 0);
    snprintf(want, sizeof want, "%s/run/misc/XWSStatus", F.home);
    CHECK(stat(want, &st) == 0);
    /* logs */
    REQUIRE(fx_put(v, "/opt/XSoft/logs/pcr.log", "log", O_TRUNC) == 0);
    snprintf(want, sizeof want, "%s/logs/pcr.log", F.home);
    CHECK(stat(want, &st) == 0);
    /* /opt/XSoft/SDS through the guest symlink /scsx: data/sds */
    REQUIRE(fx_put(v, "/scsx/new", "n", O_TRUNC) == 0);
    snprintf(want, sizeof want, "%s/data/sds/scsx/new", F.home);
    CHECK(stat(want, &st) == 0);
    /* anything else written lands in data/root */
    REQUIRE(fx_put(v, "/opt/XSoft/etc/conf", "changed", O_TRUNC) == 0);
    snprintf(want, sizeof want, "%s/data/root/opt/XSoft/etc/conf", F.home);
    CHECK(stat(want, &st) == 0);
    /* the license file */
    REQUIRE(fx_put(v, "/opt/XSoft/License/license.dat", "lic", O_TRUNC) == 0);
    snprintf(want, sizeof want, "%s/data/license.dat", F.home);
    CHECK(stat(want, &st) == 0);
    /* host passthrough: /proc is the host's, where the host has one (Linux; not macOS) */
    if (access("/proc/self", F_OK) == 0) {
        REQUIRE(vfs_resolve(v, "/proc/self", VFS_NOFOLLOW, &r) == 0);
        CHECK_EQ(r.kind, VFS_HOST);
    } else {
        CHECK(vfs_resolve(v, "/proc/self", VFS_NOFOLLOW, &r) < 0);
    }
    /* the X servers' sockets are the host's (x8proxy's, the user's display) */
    REQUIRE(vfs_resolve(v, "/tmp/.X11-unix/X20", VFS_NOFOLLOW, &r) == 0);
    CHECK_EQ(r.kind, VFS_HOST);
    CHECK_STREQ(r.host, "/tmp/.X11-unix/X20");
    vfs_free(v);
}

TEST(layout_guest_of_host)
{
    char h[1200], g[1200];
    snprintf(h, sizeof h, "%s/releases/r1/root/opt/XSoft/bin", F.home);
    REQUIRE(gvx_layout_guest_of_host(&F.L, h, g, sizeof g) == 0);
    CHECK_STREQ(g, "/opt/XSoft/bin");
    snprintf(h, sizeof h, "%s/releases/r1/root", F.home);
    REQUIRE(gvx_layout_guest_of_host(&F.L, h, g, sizeof g) == 0);
    CHECK_STREQ(g, "/");
    snprintf(h, sizeof h, "%s/data/root/opt/XSoft/GVX/newAppls", F.home);
    REQUIRE(gvx_layout_guest_of_host(&F.L, h, g, sizeof g) == 0);
    CHECK_STREQ(g, "/opt/XSoft/GVX/newAppls");
    snprintf(h, sizeof h, "%s/data/ns/A.D", F.home);
    REQUIRE(gvx_layout_guest_of_host(&F.L, h, g, sizeof g) == 0);
    CHECK_STREQ(g, "/opt/XSoft/GVX/system/ns/A.D");
    snprintf(h, sizeof h, "%s/data/sds/scsx/.gvx~6162", F.home);          /* (an escaped name) */
    REQUIRE(gvx_layout_guest_of_host(&F.L, h, g, sizeof g) == 0);
    CHECK_STREQ(g, "/opt/XSoft/SDS/scsx/ab");
    snprintf(h, sizeof h, "%s/run/tmp/x", F.home);
    REQUIRE(gvx_layout_guest_of_host(&F.L, h, g, sizeof g) == 0);
    CHECK_STREQ(g, "/tmp/x");
    REQUIRE(gvx_layout_guest_of_host(&F.L, "/proc/1", g, sizeof g) == 0);
    CHECK_STREQ(g, "/proc/1");
    /* not a file of the guest's view: none, unless the install itself is in a host
       directory the guest reaches (an install in /home is /home/... to the guest too) */
    snprintf(h, sizeof h, "%s/releases/r1/port-root/.gvx-native/opt", F.home);
    int in_host = 0;
    for (int i = 0; gvx_layout_host_prefixes[i]; i++) {
        size_t l = strlen(gvx_layout_host_prefixes[i]);
        if (!strncmp(F.home, gvx_layout_host_prefixes[i], l) && F.home[l] == '/') in_host = 1;
    }
    if (in_host) {
        REQUIRE(gvx_layout_guest_of_host(&F.L, h, g, sizeof g) == 0);
        CHECK_STREQ(g, h);
    } else
        CHECK_EQ(gvx_layout_guest_of_host(&F.L, h, g, sizeof g), -1);
    CHECK_EQ(gvx_layout_guest_of_host(&F.L, "/usr/lib", g, sizeof g), -1);
}

static struct vfs *V;

TEST(exec_twin_from_release)
{
    struct gvx_exec x;
    REQUIRE(gvx_exec_resolve(V, &F.L, "/opt/XSoft/bin/prog", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_FILE);
    CHECK_EQ(x.via, GVX_VIA_LOWER);
    CHECK(strstr(x.path, "/releases/r1/port-root/.gvx-native/opt/XSoft/bin/prog") != NULL);
    CHECK_STREQ(x.applet, "");
    /* through a guest symlink */
    REQUIRE(gvx_exec_resolve(V, &F.L, "/scsx/bin/srv", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_FILE);
    CHECK(strstr(x.path, ".gvx-native/opt/XSoft/SDS/scsx/bin/srv") != NULL);
    CHECK_STREQ(x.guest, "/opt/XSoft/SDS/scsx/bin/srv");
}

TEST(exec_stamped_copy_up)
{
    /* fixval's stamp: a write to the release file makes a copy-up that remembers it */
    int fd = vfs_open(V, "/scsx/bin/srv", O_WRONLY | O_APPEND, 0);
    REQUIRE(fd >= 0);
    CHECK(write(fd, "#VCS/01/srv/", 12) == 12);
    close(fd);
    struct vfs_res r;
    REQUIRE(vfs_resolve(V, "/scsx/bin/srv", 0, &r) == 0);
    CHECK(r.from_upper);
    struct gvx_exec x;
    REQUIRE(gvx_exec_resolve(V, &F.L, "/scsx/bin/srv", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_FILE);
    CHECK_EQ(x.via, GVX_VIA_LOWER);
    /* moved elsewhere (Start Services renames its programs): the origin names the twin */
    REQUIRE(vfs_rename(V, "/scsx/bin/srv", "/scsx/bin/_srv") == 0);
    REQUIRE(gvx_exec_resolve(V, &F.L, "/scsx/bin/_srv", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_FILE);
    CHECK_EQ(x.via, GVX_VIA_ORIGIN);
    CHECK(strstr(x.path, ".gvx-native/opt/XSoft/SDS/scsx/bin/srv") != NULL);
}

TEST(exec_copy_by_content)
{
    /* a plain copy (cp without metadata) of a release program: its bytes name the twin */
    char buf[64];
    int in = vfs_open(V, "/opt/XSoft/bin/prog", O_RDONLY, 0);
    REQUIRE(in >= 0);
    ssize_t n = read(in, buf, sizeof buf);
    close(in);
    int out = vfs_open(V, "/tmp/progcopy", O_WRONLY | O_CREAT | O_TRUNC, 0755);
    REQUIRE(out >= 0);
    CHECK(write(out, buf, (size_t)n) == n);
    close(out);
    struct gvx_exec x;
    REQUIRE(gvx_exec_resolve(V, &F.L, "/tmp/progcopy", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_FILE);
    CHECK_EQ(x.via, GVX_VIA_CONTENT);
}

/* write a guest file through the view */
static void put(const char *path, const void *b, size_t n)
{
    int fd = vfs_open(V, path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    REQUIRE(fd >= 0);
    CHECK(write(fd, b, n) == (ssize_t)n);
    close(fd);
}

TEST(exec_stamped_copy_elsewhere)
{
    /* the File Service's Install Service copies FS/p10 to bin/p10 (a new file: no origin),
       then fixval stamps the copy: the stamp differs, the program is the release's */
    char buf[256], body[256];
    int in = vfs_open(V, "/scsx/FS/p10", O_RDONLY, 0);
    REQUIRE(in >= 0);
    ssize_t n = read(in, buf, sizeof buf);
    close(in);
    REQUIRE(n > 40);
    char *st = memmem(buf, (size_t)n, "#VCS/00/58adm/FS/0053057381/", 28);
    REQUIRE(st != NULL);
    memcpy(st, "#VCS/01/58adm/FS/4020338472/", 28);
    put("/scsx/bin/p10", buf, (size_t)n);
    struct vfs_res r;
    REQUIRE(vfs_resolve(V, "/scsx/bin/p10", 0, &r) == 0);
    CHECK(r.from_upper);
    CHECK_STREQ(r.origin, "");
    struct gvx_exec x;
    REQUIRE(gvx_exec_resolve(V, &F.L, "/scsx/bin/p10", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_FILE);
    CHECK_EQ(x.via, GVX_VIA_STAMPED);
    CHECK(strstr(x.path, ".gvx-native/opt/XSoft/SDS/scsx/FS/p10") != NULL);
    /* a stamp of another length, or a change before the stamp: not the release's program */
    memcpy(body, buf, (size_t)n);
    memcpy(body + (st - buf), "#VCS/01/58adm/FS/40203384720/.........../\n", 42);
    put("/scsx/bin/p10b", body, (size_t)(st - buf) + 42);
    REQUIRE(gvx_exec_resolve(V, &F.L, "/scsx/bin/p10b", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_TRANSLATE);
    memcpy(body, buf, (size_t)n);
    body[22] ^= 1;
    put("/scsx/bin/p10c", body, (size_t)n);
    REQUIRE(gvx_exec_resolve(V, &F.L, "/scsx/bin/p10c", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_TRANSLATE);
    /* no stamp at all: only the exact bytes count */
    memcpy(body, buf, (size_t)n);
    memset(body + (st - buf), ' ', 10);
    put("/scsx/bin/p10d", body, (size_t)n);
    REQUIRE(gvx_exec_resolve(V, &F.L, "/scsx/bin/p10d", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_TRANSLATE);
}

TEST(exec_unknown_sparc)
{
    struct gvx_exec x;
    /* a release program without a twin, and a program from the NS volume: the cache */
    REQUIRE(gvx_exec_resolve(V, &F.L, "/opt/XSoft/bin/notwin", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_TRANSLATE);
    CHECK_EQ(strlen(x.sha1), 40);
    char want[1200];
    snprintf(want, sizeof want, "%s/data/port-services/native-cache/exec/%s", F.home, x.sha1);
    CHECK_STREQ(x.path, want);
    lf_bytes(lfp(&F, "data/ns/0200AB.0"), lf_sparc_hdr, 20, "helper\n", 0755);
    REQUIRE(gvx_exec_resolve(V, &F.L, "/opt/XSoft/GVX/system/ns/0200AB.0", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_TRANSLATE);
    /* translated once: the install's cache, then the release's */
    snprintf(want, sizeof want, "data/port-services/native-cache/exec/%s", x.sha1);
    lf_copy(lf_native(), lfp(&F, want), 0755);
    REQUIRE(gvx_exec_resolve(V, &F.L, "/opt/XSoft/GVX/system/ns/0200AB.0", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_FILE);
    CHECK_EQ(x.via, GVX_VIA_LOCALCACHE);
    snprintf(want, sizeof want, "releases/r1/native-cache/exec/%s", x.sha1);
    lf_copy(lf_native(), lfp(&F, want), 0755);
    REQUIRE(gvx_exec_resolve(V, &F.L, "/opt/XSoft/GVX/system/ns/0200AB.0", &x) == 0);
    CHECK_EQ(x.via, GVX_VIA_CACHE);
}

TEST(exec_pinned_and_native)
{
    struct gvx_exec x;
    REQUIRE(gvx_exec_resolve(V, &F.L, "/opt/XSoft/bin/pinned", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_FILE);
    CHECK(strstr(x.path, "/port-root/opt/XSoft/bin/pinned") != NULL);
    /* Xerox's InstallHPLJ3PrintManager.sh: rm, cp -p, chmod 4755 change nothing */
    CHECK(vfs_unlink(V, "/opt/XSoft/bin/pinned") == 0);
    CHECK(fx_put(V, "/opt/XSoft/bin/pinned", "sparc copy", O_TRUNC) == 0);
    REQUIRE(gvx_exec_resolve(V, &F.L, "/opt/XSoft/bin/pinned", &x) == 0);
    CHECK(strstr(x.path, "/port-root/opt/XSoft/bin/pinned") != NULL);
}

TEST(exec_scripts)
{
    struct gvx_exec x;
    char *out[16];
    /* the interpreter is the guest's /bin/sh: gvsh */
    REQUIRE(gvx_exec_resolve(V, &F.L, "/opt/XSoft/bin/script.sh", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_SCRIPT);
    CHECK_STREQ(x.interp, "/bin/sh");
    CHECK(strstr(x.path, "/releases/r1/port-root/opt/XSoft/port/bin/gvsh") != NULL);
    char *a1[] = {"script.sh", "one", NULL};
    REQUIRE(gvx_exec_argv(&x, a1, out, 16) == 3);
    CHECK_STREQ(out[0], "/bin/sh");
    CHECK_STREQ(out[1], "/opt/XSoft/bin/script.sh");
    CHECK_STREQ(out[2], "one");
    /* the C shell is not the guest's: as when an interpreter is missing */
    CHECK(gvx_exec_resolve(V, &F.L, "/opt/XSoft/bin/cscript", &x) < 0 && errno == ENOENT);
    /* an interpreter with an argument */
    fx_write(lfp(&F, "data/root/opt/XSoft/bin/awks"), "#!/usr/bin/awk -f\nBEGIN { print 1 }\n");
    chmod(lfp(&F, "data/root/opt/XSoft/bin/awks"), 0755);
    REQUIRE(gvx_exec_resolve(V, &F.L, "/opt/XSoft/bin/awks", &x) == 0);
    CHECK_STREQ(x.interp_arg, "-f");
    char *a2[] = {"awks", NULL};
    REQUIRE(gvx_exec_argv(&x, a2, out, 16) == 3);
    CHECK_STREQ(out[0], "/usr/bin/awk");
    CHECK_STREQ(out[1], "-f");
    CHECK_STREQ(out[2], "/opt/XSoft/bin/awks");
    /* no "#!": the Bourne shell, as Solaris' shells treat it */
    REQUIRE(gvx_exec_resolve(V, &F.L, "/opt/XSoft/bin/plain", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_SCRIPT);
    CHECK_STREQ(x.interp, "/bin/sh");
    CHECK(strstr(x.path, "/opt/XSoft/port/bin/gvsh") != NULL);
    /* an interpreter that is a script itself: not run (as execve) */
    fx_write(lfp(&F, "data/root/opt/XSoft/bin/viascript"), "#!/opt/XSoft/bin/script.sh\n");
    chmod(lfp(&F, "data/root/opt/XSoft/bin/viascript"), 0755);
    CHECK(gvx_exec_resolve(V, &F.L, "/opt/XSoft/bin/viascript", &x) < 0);
    /* a guest working directory resolves relative program paths */
    REQUIRE(vfs_chdir(V, "/opt/XSoft") == 0);
    REQUIRE(gvx_exec_resolve(V, &F.L, "bin/script.sh", &x) == 0);
    CHECK_STREQ(x.guest, "/opt/XSoft/bin/script.sh");
    vfs_chdir(V, "/");
}

TEST(exec_shells_and_commands)
{
    struct gvx_exec x;
    char *out[16];
    /* /bin/sh: gvsh, by the name it was run by */
    REQUIRE(gvx_exec_resolve(V, &F.L, "/bin/sh", &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_FILE);
    CHECK_STREQ(x.guest, GVX_GVSH);
    CHECK_STREQ(x.applet, "sh");
    char *a[] = {"sh", "-c", "cd /nowhere; echo x", NULL};
    REQUIRE(gvx_exec_argv(&x, a, out, 16) == 3);
    CHECK_STREQ(out[0], "sh");
    CHECK_STREQ(out[2], "cd /nowhere; echo x");
    char *login[] = {"-sh", NULL};
    REQUIRE(gvx_exec_argv(&x, login, out, 16) == 1);
    CHECK_STREQ(out[0], "-sh");
    /* argv[0] another name: the command's */
    REQUIRE(gvx_exec_resolve(V, &F.L, "/usr/sbin/swap", &x) == 0);
    CHECK_STREQ(x.applet, "swap");
    char *sw[] = {"/opt/XSoft/bin/whatever", "-s", NULL};
    REQUIRE(gvx_exec_argv(&x, sw, out, 16) == 2);
    CHECK_STREQ(out[0], "swap");
    CHECK_STREQ(out[1], "-s");
    char *sw2[] = {"/usr/sbin/swap", "-s", NULL};
    REQUIRE(gvx_exec_argv(&x, sw2, out, 16) == 2);
    CHECK_STREQ(out[0], "/usr/sbin/swap");
    REQUIRE(gvx_exec_resolve(V, &F.L, "/usr/ucb/echo", &x) == 0);
    CHECK_STREQ(x.applet, "echo");
    /* gvsh by its own name keeps argv */
    REQUIRE(gvx_exec_resolve(V, &F.L, GVX_GVSH, &x) == 0);
    CHECK_STREQ(x.applet, "gvsh");
    char *g[] = {"sh", "-c", "true", NULL};
    REQUIRE(gvx_exec_argv(&x, g, out, 16) == 3);
    CHECK_STREQ(out[0], "sh");
    /* a command the view does not have: no host program stands in */
    CHECK(gvx_exec_resolve(V, &F.L, "/usr/bin/no-such-command-gvx", &x) < 0 && errno == ENOENT);
    CHECK(gvx_exec_resolve(V, &F.L, "/bin/csh", &x) < 0 && errno == ENOENT);
    CHECK(gvx_exec_resolve(V, &F.L, "/usr/openwin/bin/xhost", &x) < 0 && errno == ENOENT);
    CHECK(gvx_exec_resolve(V, &F.L, "/opt/XSoft/bin/missing", &x) < 0 && errno == ENOENT);
    CHECK(gvx_exec_resolve(V, &F.L, "/opt/XSoft/bin", &x) < 0 && errno == EACCES);
    CHECK(gvx_exec_resolve(V, &F.L, "", &x) < 0);
    /* outside a session: the host's files */
    REQUIRE(gvx_exec_resolve(NULL, NULL, lf_native(), &x) == 0);
    CHECK_EQ(x.kind, GVX_EXEC_FILE);
    CHECK_STREQ(x.path, lf_native());
    CHECK_STREQ(x.applet, "");
}

TEST(exec_magic)
{
    CHECK_EQ(gvx_exec_magic(lf_sparc_hdr, 20), 's');
    CHECK_EQ(gvx_exec_magic((const unsigned char *)"#!/bin/sh\n", 10), 'x');
    CHECK_EQ(gvx_exec_magic((const unsigned char *)"echo hi\n", 8), 't');
    CHECK_EQ(gvx_exec_magic((const unsigned char *)"a\0b", 3), 'e');
    FILE *f = fopen(lf_native(), "rb");
    unsigned char h[64];
    size_t n = f ? fread(h, 1, sizeof h, f) : 0;
    if (f) fclose(f);
    CHECK_EQ(gvx_exec_magic(h, n), 'n');
}

TEST(sha1)
{
    unsigned char d[20];
    char hex[41];
    gvx_sha1("abc", 3, d);
    for (int i = 0; i < 20; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    CHECK_STREQ(hex, "a9993e364706816aba3e25717850c26c9cd0d89d");
    gvx_sha1("", 0, d);
    for (int i = 0; i < 20; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    CHECK_STREQ(hex, "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    char p[1100];
    snprintf(p, sizeof p, "%s/abc", F.home);
    fx_write(p, "abc");
    CHECK(gvx_sha1_file(p, hex) == 0);
    CHECK_STREQ(hex, "a9993e364706816aba3e25717850c26c9cd0d89d");
}

int main(void)
{
    lf_init(&F, 1);
    RUN(layout_session_roundtrip);
    RUN(layout_session_vfs_settings);
    RUN(layout_mounts);
    RUN(layout_guest_of_host);
    V = gvx_layout_vfs(&F.L, 1000, 1000);
    if (!V) { perror("vfs"); return 2; }
    RUN(exec_twin_from_release);
    RUN(exec_stamped_copy_up);
    RUN(exec_copy_by_content);
    RUN(exec_stamped_copy_elsewhere);
    RUN(exec_unknown_sparc);
    RUN(exec_pinned_and_native);
    RUN(exec_scripts);
    RUN(exec_shells_and_commands);
    RUN(exec_magic);
    RUN(sha1);
    vfs_free(V);
    lf_cleanup(&F);
    return harness_done();
}
