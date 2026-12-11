/* test_bridge.c - the shell bridge (bridge/gvxbridge.c): host shells and commands under
 * LD_PRELOAD see the session's view for the guest's directories, and only for them. */
#include "harness.h"
#include "layout_fixture.h"
#include <sys/wait.h>
#include <limits.h>

#ifndef BRIDGE_SO
#error BRIDGE_SO: the path of gvxbridge.so
#endif

static struct lfix F;
static char bridge[PATH_MAX];

/* run "sh -c CMD" in the session; stdout into out */
static int sh(const char *cmd, char *out, size_t n)
{
    int p[2];
    if (pipe(p) < 0) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(p[1], 1);
        close(p[0]); close(p[1]);
        char sess[700], sid[600], home[600], pre[PATH_MAX + 16], gb[PATH_MAX + 16];
        snprintf(home, sizeof home, "GVX_HOME=%s", F.home);
        snprintf(sess, sizeof sess, "GVX_SESSION=%s", gvx_layout_session(&F.L, sid, sizeof sid));
        snprintf(pre, sizeof pre, "LD_PRELOAD=%s", bridge);
        snprintf(gb, sizeof gb, "GVX_BRIDGE=%s", bridge);     /* not yet in port-services */
        char *env[] = {home, sess, pre, gb, "GVX_CWD=/", "PATH=/usr/bin:/bin", NULL};
        execle("/bin/sh", "sh", "-c", cmd, (char *)NULL, env);
        _exit(127);
    }
    close(p[1]);
    size_t o = 0;
    ssize_t r;
    while (o + 1 < n && (r = read(p[0], out + o, n - 1 - o)) > 0) o += (size_t)r;
    out[o] = 0;
    close(p[0]);
    int st;
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int host_exists(const char *rel)
{
    struct stat st;
    return lstat(lfp(&F, rel), &st) == 0;
}

TEST(read_release_file)
{
    char out[4096];
    CHECK_EQ(sh("cat /opt/XSoft/etc/conf", out, sizeof out), 0);
    CHECK_STREQ(out, "conf\n");
    /* host paths are the host's */
    CHECK_EQ(sh("test -d /usr && echo yes", out, sizeof out), 0);
    CHECK_STREQ(out, "yes\n");
}

TEST(cp_release_files)
{
    /* GNU cp compares the source's stat (statx) with fstat of what it opened: the
       device and inode must be the same (else "replaced while being copied") */
    char out[4096];
    CHECK_EQ(sh("cp -r /opt/XSoft/etc /tmp/cp-test 2>&1 && cat /tmp/cp-test/conf && cp /opt/XSoft/etc/conf /tmp/cp-test/c2 2>&1 && cat /tmp/cp-test/c2",
                out, sizeof out), 0);
    CHECK_STREQ(out, "conf\nconf\n");
}

TEST(rm_r_release_dir)
{
    /* GNU rm -r walks with directory descriptors (fts): entries that come from the
       release are removed (whiteouts), and the directory goes */
    char out[4096];
    CHECK_EQ(sh("cp -r /opt/XSoft/etc /opt/XSoft/etc2 && rm -r /opt/XSoft/etc 2>&1; ls /opt/XSoft", out, sizeof out), 0);
    CHECK(!strstr(out, "rm:") && !strstr(out, "\netc\n") && strstr(out, "etc2\n"));
    CHECK_EQ(sh("rm -r /opt/XSoft/etc2 2>&1; ls /opt/XSoft", out, sizeof out), 0);
    CHECK(!strstr(out, "rm:") && !strstr(out, "etc"));
}

TEST(tmp_is_the_sessions)
{
    char out[4096], hp[256];
    snprintf(hp, sizeof hp, "/tmp/gvxbridge-test-%d", (int)getpid());
    char cmd[600];
    snprintf(cmd, sizeof cmd, "echo x > %s && cat %s", hp, hp);
    CHECK_EQ(sh(cmd, out, sizeof out), 0);
    CHECK_STREQ(out, "x\n");
    CHECK(host_exists("run/tmp"));
    char rel[300];
    snprintf(rel, sizeof rel, "run%s", hp);
    CHECK(host_exists(rel));
    struct stat st;
    CHECK(lstat(hp, &st) < 0);     /* nothing in the host's /tmp */
}

TEST(cwd_and_listing)
{
    char out[4096];
    CHECK_EQ(sh("cd /opt/XSoft/bin && pwd && /bin/pwd && ls", out, sizeof out), 0);
    CHECK_STREQ(out, "/opt/XSoft/bin\n/opt/XSoft/bin\ncscript\nnotwin\npinned\nplain\nprog\nscript.sh\n");
    CHECK_EQ(sh("cd /scsx/bin && /bin/pwd", out, sizeof out), 0);
    CHECK_STREQ(out, "/opt/XSoft/SDS/scsx/bin\n");
    /* relative paths from a guest directory */
    CHECK_EQ(sh("cd /opt/XSoft && cat etc/conf && cat ./bin/../etc/conf", out, sizeof out), 0);
    CHECK_STREQ(out, "conf\nconf\n");
}

TEST(changes_go_to_data)
{
    char out[4096];
    CHECK_EQ(sh("echo more >> /opt/XSoft/etc/conf && cat /opt/XSoft/etc/conf", out, sizeof out), 0);
    CHECK_STREQ(out, "conf\nmore\n");
    FILE *f = fopen(lfp(&F, "releases/r1/root/opt/XSoft/etc/conf"), "r");
    REQUIRE(f);
    char b[64] = "";
    CHECK(fgets(b, sizeof b, f) != NULL);
    CHECK(fgets(b + strlen(b), (int)(sizeof b - strlen(b)), f) == NULL);
    fclose(f);
    CHECK_STREQ(b, "conf\n");
    CHECK(host_exists("data/root/opt/XSoft/etc/conf"));
    CHECK_EQ(sh("rm /opt/XSoft/bin/plain && ls /opt/XSoft/bin", out, sizeof out), 0);
    CHECK_STREQ(out, "cscript\nnotwin\npinned\nprog\nscript.sh\n");
    CHECK(host_exists("releases/r1/root/opt/XSoft/bin/plain"));
    CHECK(host_exists("data/root/opt/XSoft/bin/.wh.plain"));
    /* across mounts (/tmp to /opt): mv copies */
    CHECK_EQ(sh("echo moved > /tmp/m && mv /tmp/m /opt/XSoft/etc/m && cat /opt/XSoft/etc/m && ls /tmp", out, sizeof out), 0);
    CHECK(strstr(out, "moved\n") == out);
    CHECK(!strstr(out, "\nm\n"));
    CHECK(host_exists("data/root/opt/XSoft/etc/m"));
    CHECK(!host_exists("run/tmp/m"));
    CHECK_EQ(sh("mkdir -p /opt/XSoft/new/dir && touch /opt/XSoft/new/dir/f && rm -r /opt/XSoft/new && ls /opt/XSoft", out, sizeof out), 0);
    CHECK(!strstr(out, "new"));
}

TEST(exec_dispatch)
{
    char out[4096];
    CHECK_EQ(sh("/opt/XSoft/bin/script.sh", out, sizeof out), 0);
    CHECK_STREQ(out, "hi\n");
    CHECK_EQ(sh("cd /opt/XSoft/bin && ./script.sh && PATH=/opt/XSoft/bin:$PATH script.sh", out, sizeof out), 0);
    CHECK_STREQ(out, "hi\nhi\n");
    /* a SPARC program runs as its twin (here a copy of true) */
    CHECK_EQ(sh("/opt/XSoft/bin/prog && echo ok", out, sizeof out), 0);
    CHECK_STREQ(out, "ok\n");
    /* a script sees the guest's working directory */
    fx_write(lfp(&F, "data/root/opt/XSoft/bin/where"), "#!/bin/sh\npwd\n/bin/pwd\n");
    chmod(lfp(&F, "data/root/opt/XSoft/bin/where"), 0755);
    CHECK_EQ(sh("cd /opt/XSoft/etc && /opt/XSoft/bin/where", out, sizeof out), 0);
    CHECK_STREQ(out, "/opt/XSoft/etc\n/opt/XSoft/etc\n");
}

int main(void)
{
    if (!realpath(BRIDGE_SO, bridge)) { perror(BRIDGE_SO); return 2; }
    lf_init(&F, 1);
    RUN(read_release_file);
    RUN(cp_release_files);
    RUN(tmp_is_the_sessions);
    RUN(cwd_and_listing);
    RUN(changes_go_to_data);
    RUN(exec_dispatch);
    RUN(rm_r_release_dir);
    lf_cleanup(&F);
    return harness_done();
}
