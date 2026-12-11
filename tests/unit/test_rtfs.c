/* test_rtfs.c - the runtime's file layer (runtime/rt_fs.c) without a translated program:
 * host paths without a session, the session's view with one, ndbm file names, the
 * runtime's own files and directory listings. */
#include "harness.h"
#include "layout_fixture.h"
#include "rt_fs.h"
#include <stdarg.h>

/* what rt_fs.c takes from the rest of the runtime */
uint32_t rt_nofile_cur = 1024;
unsigned rt_trace;
static int lifted;
void rt_nofile_lift(int on) { lifted += on ? 1 : -1; }
void rt_log(const char *fmt, ...)
{
    if (!getenv("TEST_VERBOSE")) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static struct lfix F;

static int exists(const char *p)
{
    struct stat st;
    return lstat(p, &st) == 0;
}

static char *slurp(const char *p, char *b, size_t n)
{
    FILE *f = fopen(p, "r");
    b[0] = 0;
    if (!f) return b;
    size_t r = fread(b, 1, n - 1, f);
    b[r] = 0;
    fclose(f);
    return b;
}

/* ---------------------------------------------------------------- no session */
TEST(dbm_no_session)
{
    char d[600], p[700], host[1024];
    snprintf(d, sizeof d, "%s/plain-host", F.home);
    mkdir(d, 0755);
    /* a host ndbm left NAME.db: it becomes NAME.dir */
    snprintf(p, sizeof p, "%s/users.db", d);
    fx_write(p, "dbm bytes");
    snprintf(p, sizeof p, "%s/users", d);
    int pag = -1;
    CHECK_EQ(rt_fs_dbm_files(p, O_RDONLY, 0, 0644, host, sizeof host, &pag), 0);
    CHECK(pag >= 0);
    snprintf(p, sizeof p, "%s/users.dir", d);
    CHECK_STREQ(host, p);
    char b[64];
    CHECK_STREQ(slurp(p, b, sizeof b), "dbm bytes");
    snprintf(p, sizeof p, "%s/users.db", d);
    CHECK(!exists(p));
    snprintf(p, sizeof p, "%s/users.pag", d);
    CHECK(exists(p));
    close(pag);
    rt_fs_fd_closed(pag);
    /* missing without O_CREAT: ENOENT; with it, an empty NAME.dir */
    snprintf(p, sizeof p, "%s/none", d);
    errno = 0;
    CHECK_EQ(rt_fs_dbm_files(p, O_RDONLY, 0, 0644, host, sizeof host, &pag), -1);
    CHECK_EQ(errno, ENOENT);
    CHECK_EQ(rt_fs_dbm_files(p, O_RDWR, 1, 0644, host, sizeof host, &pag), 0);
    snprintf(p, sizeof p, "%s/none.dir", d);
    CHECK(exists(p));
    close(pag);
    rt_fs_fd_closed(pag);
    /* NAME.dir present: a stale NAME.db is left alone */
    snprintf(p, sizeof p, "%s/none.db", d);
    fx_write(p, "stale");
    snprintf(p, sizeof p, "%s/none", d);
    CHECK_EQ(rt_fs_dbm_files(p, O_RDONLY, 0, 0644, host, sizeof host, &pag), 0);
    snprintf(p, sizeof p, "%s/none.db", d);
    CHECK(exists(p));
    close(pag);
    rt_fs_fd_closed(pag);
}

TEST(run_path_no_session)
{
    char b[1024], want[1024];
    setenv("TMPDIR", F.home, 1);
    rt_run_path("x/y", "fallback/z", b, sizeof b);
    snprintf(want, sizeof want, "%s/fallback/z", F.home);
    CHECK_STREQ(b, want);
    snprintf(want, sizeof want, "%s/fallback", F.home);
    CHECK(exists(want));
}

/* ---------------------------------------------------------------- the session */
static void start_session(void)
{
    char sid[600];
    setenv("GVX_HOME", F.home, 1);
    setenv("GVX_SESSION", gvx_layout_session(&F.L, sid, sizeof sid), 1);
    setenv("GVX_CWD", "/opt/XSoft", 1);
    rt_fs_init();
}

TEST(session_view)
{
    REQUIRE(rt_vfs != NULL);
    CHECK_EQ(lifted, 0);
    /* the runtime registered itself */
    char p[64];
    snprintf(p, sizeof p, "run/pids/%d", (int)getpid());
    CHECK(exists(lfp(&F, p)));
    /* relative to the guest's working directory */
    int fd = rt_fs_open("etc/conf", O_RDONLY, 0);
    REQUIRE(fd >= 0);
    char b[64] = "";
    CHECK_EQ(read(fd, b, sizeof b), 5);
    CHECK_STREQ(rt_fs_fd_path(fd), "/opt/XSoft/etc/conf");
    struct stat st;
    CHECK_EQ(rt_fs_fstat(fd, &st), 0);
    CHECK(S_ISREG(st.st_mode));
    close(fd);
    rt_fs_fd_closed(fd);
    CHECK(rt_fs_fd_path(fd) == NULL);
    /* the guest's owners and modes from the release's attributes */
    CHECK_EQ(rt_fs_stat("/opt/XSoft/SDS/scsx/bin/srv", &st, 1), 0);
    CHECK_EQ(st.st_uid, 0u);
    CHECK_EQ(st.st_gid, 5u);
    CHECK_EQ(st.st_mode & 07777, 04755u);
    /* a guest symlink */
    CHECK_EQ(rt_fs_stat("/scsx/bin/srv", &st, 1), 0);
    CHECK_EQ(rt_fs_stat("/scsx", &st, 0), 0);
    CHECK(S_ISLNK(st.st_mode));
    char l[256];
    ssize_t n = rt_fs_readlink("/scsx", l, sizeof l - 1);
    REQUIRE(n > 0);
    l[n] = 0;
    CHECK_STREQ(l, "opt/XSoft/SDS/scsx");
    /* writes go to data/, the release stays as built */
    fd = rt_fs_open("/opt/XSoft/etc/conf", O_WRONLY | O_APPEND, 0);
    REQUIRE(fd >= 0);
    CHECK_EQ(write(fd, "more\n", 5), 5);
    close(fd);
    rt_fs_fd_closed(fd);
    CHECK_STREQ(slurp(lfp(&F, "releases/r1/root/opt/XSoft/etc/conf"), b, sizeof b), "conf\n");
    CHECK_STREQ(slurp(lfp(&F, "data/root/opt/XSoft/etc/conf"), b, sizeof b), "conf\nmore\n");
    /* cwd */
    CHECK_EQ(rt_fs_chdir("bin"), 0);
    char c[256];
    CHECK_STREQ(rt_fs_getcwd(c, sizeof c), "/opt/XSoft/bin");
    CHECK_EQ(rt_fs_chdir("/opt/XSoft"), 0);
    CHECK_EQ(rt_fs_chdir("/nonexistent"), -1);
    CHECK_EQ(errno, ENOENT);
    /* no descriptors were left lifted */
    CHECK_EQ(lifted, 0);
}

TEST(session_listing)
{
    struct rt_dir *d = rt_fs_opendir("/opt/XSoft/bin");
    REQUIRE(d);
    char names[512] = "";
    const char *e;
    uint64_t ino;
    int type;
    while ((e = rt_fs_readdir(d, &ino, &type))) {
        if (!strcmp(e, ".") || !strcmp(e, "..")) continue;
        strcat(names, e);
        strcat(names, " ");
    }
    rt_fs_closedir(d);
    /* the merged view (root and port-root), the release's twins hidden */
    CHECK(strstr(names, "prog "));
    CHECK(strstr(names, "pinned "));
    CHECK(strstr(names, "script.sh "));
    CHECK(!strstr(names, ".gvx-native"));
    /* getdents on a descriptor of the view's directory */
    int fd = rt_fs_open("/opt/XSoft/bin", O_RDONLY | O_DIRECTORY, 0);
    REQUIRE(fd >= 0);
    char buf[4096];
    int64_t pos = 0;
    long total = 0, r;
    int count = 0;
    while ((r = rt_fs_getdents(fd, buf, sizeof buf, &pos)) > 0) {
        for (long o = 0; o < r;) {
            unsigned short reclen;
            memcpy(&reclen, buf + o + 16, 2);
            count++;
            o += reclen;
        }
        total += r;
    }
    CHECK_EQ(r, 0);
    CHECK(total > 0);
    CHECK_EQ(count, 8);         /* . .. cscript notwin pinned plain prog script.sh */
    close(fd);
    rt_fs_fd_closed(fd);
    /* a descriptor another of the guest's processes opened and passed over: the
       directory of one layer, listed as the view's directory */
    fd = open(lfp(&F, "releases/r1/root/opt/XSoft/bin"), O_RDONLY | O_DIRECTORY);
    REQUIRE(fd >= 0);
    CHECK_STREQ(rt_fs_fd_path(fd), "/opt/XSoft/bin");
    pos = 0;
    count = 0;
    while ((r = rt_fs_getdents(fd, buf, sizeof buf, &pos)) > 0)
        for (long o = 0; o < r;) {
            unsigned short reclen;
            memcpy(&reclen, buf + o + 16, 2);
            count++;
            o += reclen;
        }
    CHECK_EQ(count, 8);
    close(fd);
    rt_fs_fd_closed(fd);
    /* a plain file the runtime did not open stays unknown */
    fd = open(lfp(&F, "releases/r1/root/opt/XSoft/etc/conf"), O_RDONLY);
    REQUIRE(fd >= 0);
    CHECK(rt_fs_fd_path(fd) == NULL);
    close(fd);
}

TEST(session_dbm)
{
    /* a NAME.db in the release: renamed in the view (the release keeps its file) */
    fx_write(lfp(&F, "data/root/opt/XSoft/etc/acct.db"), "release dbm");
    char host[1024];
    int pag = -1;
    CHECK_EQ(rt_fs_dbm_files("/opt/XSoft/etc/acct", O_RDWR, 0, 0644, host, sizeof host, &pag), 0);
    CHECK_STREQ(host, lfp(&F, "data/root/opt/XSoft/etc/acct.dir"));
    char b[64];
    CHECK_STREQ(slurp(host, b, sizeof b), "release dbm");
    struct stat st;
    CHECK_EQ(rt_fs_stat("/opt/XSoft/etc/acct.db", &st, 1), -1);
    CHECK_EQ(rt_fs_stat("/opt/XSoft/etc/acct.pag", &st, 1), 0);
    close(pag);
    rt_fs_fd_closed(pag);
    /* a database of the release opened for writing: copied up first */
    fx_write(lfp(&F, "releases/r1/root/opt/XSoft/etc/rel.dir"), "lower");
    vfs_free(rt_vfs);   /* (the fixture added a release file: a fresh view) */
    rt_vfs = NULL;
    char idx[1024], l0[600], l1[600], a[600], err[256];
    struct vfs_build_layer layers[2];
    snprintf(l0, sizeof l0, "%s", lfp(&F, "releases/r1/root"));
    snprintf(l1, sizeof l1, "%s", lfp(&F, "releases/r1/port-root"));
    snprintf(a, sizeof a, "%s", lfp(&F, "releases/r1/attrs"));
    snprintf(idx, sizeof idx, "%s", lfp(&F, "releases/r1/vfs-sds.idx"));
    layers[0].name = "root"; layers[0].dir = l0;
    layers[1].name = "port-root"; layers[1].dir = l1;
    REQUIRE(vfs_idx_build(idx, layers, 2, a, err, sizeof err) == 0);
    rt_fs_init();
    REQUIRE(rt_vfs != NULL);
    CHECK_EQ(rt_fs_dbm_files("/opt/XSoft/etc/rel", O_RDONLY, 0, 0644, host, sizeof host, &pag), 0);
    CHECK_STREQ(host, lfp(&F, "releases/r1/root/opt/XSoft/etc/rel.dir"));
    close(pag);
    rt_fs_fd_closed(pag);
    CHECK_EQ(rt_fs_dbm_files("/opt/XSoft/etc/rel", O_RDWR, 0, 0644, host, sizeof host, &pag), 0);
    CHECK_STREQ(host, lfp(&F, "data/root/opt/XSoft/etc/rel.dir"));
    CHECK_STREQ(slurp(host, b, sizeof b), "lower");
    close(pag);
    rt_fs_fd_closed(pag);
}

TEST(session_run_files)
{
    char b[1024];
    rt_run_path("locks/gxnl-1-x", "fallback", b, sizeof b);
    CHECK_STREQ(b, lfp(&F, "run/locks/gxnl-1-x"));
    CHECK(exists(lfp(&F, "run/locks")));
    /* a socket's host name: a new file of the session's /tmp */
    char h[1024];
    REQUIRE(rt_fs_host("/tmp/.sock", 1, h, sizeof h));
    CHECK_STREQ(h, lfp(&F, "run/tmp/.sock"));
    rt_fs_exit();
    char p[64];
    snprintf(p, sizeof p, "run/pids/%d", (int)getpid());
    CHECK(!exists(lfp(&F, p)));
}

int main(void)
{
    lf_init(&F, 1);
    RUN(dbm_no_session);
    RUN(run_path_no_session);
    start_session();
    RUN(session_view);
    RUN(session_listing);
    RUN(session_dbm);
    RUN(session_run_files);
    lf_cleanup(&F);
    return harness_done();
}
