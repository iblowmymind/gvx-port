/* test_gvsh.c - gvsh (gvsh/): the shell and its commands work on the session's view of the
 * file system (vfs/redirect.h), with the Bourne shell's and Solaris's behaviour where
 * Xerox scripts depend on it. */
#include "harness.h"
#include "layout_fixture.h"
#include <sys/wait.h>
#include <limits.h>
#include <stdarg.h>

#ifndef GVSH_BIN
#error GVSH_BIN: the path of the gvsh program
#endif

static struct lfix F;
static char gvsh[PATH_MAX];

/* run gvsh with argv (NULL-terminated, argv[0] the name it is called by) in the session
   (or outside one: insession 0); stdout and stderr into out; the exit status */
static int runv(int insession, const char *cwd, char *out, size_t n, const char *const *argv)
{
    int p[2];
    if (pipe(p) < 0) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(p[1], 1);
        dup2(p[1], 2);
        close(p[0]); close(p[1]);
        char sess[700], sid[600], home[600], cw[600];
        snprintf(home, sizeof home, "GVX_HOME=%s", F.home);
        snprintf(sess, sizeof sess, "GVX_SESSION=%s", gvx_layout_session(&F.L, sid, sizeof sid));
        snprintf(cw, sizeof cw, "GVX_CWD=%s", cwd ? cwd : "/");
        char *env[] = {home, sess, cw, "PATH=/usr/bin:/bin:/usr/sbin", "TZ=UTC", NULL};
        char *noenv[] = {"PATH=/usr/bin:/bin", "TZ=UTC", NULL};
        execve(gvsh, (char *const *)argv, insession ? env : noenv);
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
#define RUNG(out, ...) runv(1, NULL, out, sizeof out, (const char *const[]){__VA_ARGS__, NULL})
#define RUNIN(cwd, out, ...) runv(1, cwd, out, sizeof out, (const char *const[]){__VA_ARGS__, NULL})
/* "sh -c CMD" in the session */
#define SH(out, cmd) RUNG(out, "sh", "-c", cmd)

static int host_exists(const char *rel)
{
    struct stat st;
    return lstat(lfp(&F, rel), &st) == 0;
}

TEST(shell_builtins_see_the_view)
{
    char out[4096];
    CHECK_EQ(SH(out, "cd /opt/XSoft/bin && pwd && echo *"), 0);
    CHECK_STREQ(out, "/opt/XSoft/bin\ncscript notwin pinned plain prog script.sh\n");
    /* a guest symlink to a directory: pwd -P gives the physical guest path */
    CHECK_EQ(SH(out, "cd /scsx/bin && pwd && pwd -P"), 0);
    CHECK_STREQ(out, "/scsx/bin\n/opt/XSoft/SDS/scsx/bin\n");
    CHECK_EQ(SH(out, "test -d /opt/XSoft/etc && test -f /opt/XSoft/etc/conf && test -x /opt/XSoft/bin/prog && "
                     "! test -e /opt/XSoft/nothing && echo ok"), 0);
    CHECK_STREQ(out, "ok\n");
    CHECK_EQ(SH(out, "read l < /opt/XSoft/etc/conf; echo \"<$l>\"; while read a; do echo \"[$a]\"; done < /opt/XSoft/etc/conf"), 0);
    CHECK_STREQ(out, "<conf>\n[conf]\n");
    /* the working directory comes from GVX_CWD */
    CHECK_EQ(RUNIN("/opt/XSoft/etc", out, "sh", "-c", "pwd; read l < conf; echo $l"), 0);
    CHECK_STREQ(out, "/opt/XSoft/etc\nconf\n");
}

TEST(failing_cd_ends_the_shell)
{
    /* the Bourne shell: cd is a special built-in, its failure ends a non-interactive shell */
    char out[4096];
    int rc = SH(out, "cd /opt/XSoft/nothing; echo notreached");
    CHECK(rc != 0);
    CHECK(!strstr(out, "notreached"));
    CHECK(strstr(out, "can't cd") != NULL);
    /* also where its status is tested, as in Solaris's sh: a subshell keeps the shell */
    CHECK(SH(out, "cd /opt/XSoft/nothing 2>/dev/null || echo handled") != 0);
    CHECK_STREQ(out, "");
    CHECK_EQ(SH(out, "(cd /opt/XSoft/nothing) 2>/dev/null || echo handled"), 0);
    CHECK_STREQ(out, "handled\n");
}

TEST(redirections_go_to_the_session)
{
    char out[4096], cmd[1024], hp[256], rel[300];
    snprintf(hp, sizeof hp, "/tmp/gvsh-test-%d", (int)getpid());
    snprintf(cmd, sizeof cmd, "echo x > %s && echo y >> %s && read a < %s && echo $a", hp, hp, hp);
    CHECK_EQ(SH(out, cmd), 0);
    CHECK_STREQ(out, "x\n");
    snprintf(rel, sizeof rel, "run%s", hp);
    CHECK(host_exists(rel));
    struct stat st;
    CHECK(lstat(hp, &st) < 0);          /* nothing in the host's /tmp */
    CHECK_EQ(SH(out, "echo more >> /opt/XSoft/etc/conf2"), 0);
    CHECK(host_exists("data/root/opt/XSoft/etc/conf2"));
    CHECK(!host_exists("releases/r1/root/opt/XSoft/etc/conf2"));
}

TEST(commands)
{
    char out[8192];
    CHECK_EQ(RUNG(out, "cat", "/opt/XSoft/etc/conf"), 0);
    CHECK_STREQ(out, "conf\n");
    CHECK_EQ(RUNG(out, "ls", "/opt/XSoft/bin"), 0);
    CHECK_STREQ(out, "cscript\nnotwin\npinned\nplain\nprog\nscript.sh\n");
    CHECK_EQ(RUNIN("/opt/XSoft", out, "ls", "-d", "bin", "etc"), 0);
    CHECK_STREQ(out, "bin\netc\n");
    CHECK_EQ(RUNG(out, "head", "-1", "/opt/XSoft/bin/script.sh"), 0);
    CHECK_STREQ(out, "#!/bin/sh\n");
    CHECK_EQ(RUNG(out, "grep", "-l", "echo hi", "/opt/XSoft/bin/script.sh", "/opt/XSoft/bin/cscript", "/opt/XSoft/etc/conf"), 0);
    CHECK_STREQ(out, "/opt/XSoft/bin/script.sh\n/opt/XSoft/bin/cscript\n");
    CHECK_EQ(RUNG(out, "find", "/opt/XSoft", "-name", "s*", "-type", "f"), 0);
    CHECK(strstr(out, "/opt/XSoft/bin/script.sh\n") && strstr(out, "/opt/XSoft/SDS/scsx/bin/srv\n"));
    CHECK_EQ(RUNG(out, "awk", "-F:", "{ print NR \":\" $1 }", "/opt/XSoft/etc/conf"), 0);
    CHECK_STREQ(out, "1:conf\n");
    CHECK_EQ(RUNG(out, "sed", "s/c/C/", "/opt/XSoft/etc/conf"), 0);
    CHECK_STREQ(out, "Conf\n");
    CHECK_EQ(RUNG(out, "wc", "-l", "/opt/XSoft/bin/script.sh"), 0);
    CHECK(strstr(out, "2 /opt/XSoft/bin/script.sh") != NULL);
    CHECK_EQ(RUNG(out, "pwd"), 0);
    CHECK_STREQ(out, "/\n");
    CHECK_EQ(RUNIN("/scsx/bin", out, "pwd"), 0);
    CHECK_STREQ(out, "/scsx/bin\n");
    /* a guest name for a native program: argv[0] names the command */
    CHECK_EQ(RUNG(out, "-sh", "-c", "echo login"), 0);
    CHECK_STREQ(out, "login\n");
    CHECK_EQ(RUNG(out, "gvsh", "basename", "/a/b/c"), 0);
    CHECK_STREQ(out, "c\n");
    CHECK_EQ(RUNG(out, "nawk", "BEGIN { printf \"%d\\n\", 6 * 7 }"), 0);
    CHECK_STREQ(out, "42\n");
}

TEST(copies_and_removals)
{
    /* cp, mv and rm walk directories with descriptors: entries of the release are copied
       from the release and removed with whiteouts */
    char out[8192];
    CHECK_EQ(RUNG(out, "cp", "-r", "/opt/XSoft/etc", "/tmp/cp-test"), 0);
    CHECK_STREQ(out, "");
    CHECK_EQ(RUNG(out, "cat", "/tmp/cp-test/conf"), 0);
    CHECK_STREQ(out, "conf\n");
    CHECK(host_exists("run/tmp/cp-test/conf"));
    CHECK_EQ(RUNG(out, "cp", "-r", "/opt/XSoft/etc", "/opt/XSoft/etc2"), 0);
    CHECK_EQ(RUNG(out, "rm", "-r", "/opt/XSoft/etc"), 0);
    CHECK_STREQ(out, "");
    CHECK_EQ(RUNG(out, "ls", "/opt/XSoft"), 0);
    CHECK(!strstr(out, "etc\n") && strstr(out, "etc2\n"));
    CHECK(host_exists("releases/r1/root/opt/XSoft/etc/conf"));
    CHECK(host_exists("data/root/opt/XSoft/.wh.etc"));
    CHECK_EQ(RUNG(out, "mv", "/opt/XSoft/etc2", "/opt/XSoft/etc"), 0);
    CHECK_EQ(RUNG(out, "cat", "/opt/XSoft/etc/conf"), 0);
    CHECK_STREQ(out, "conf\n");
    /* across mounts (/tmp to /opt): mv copies */
    CHECK_EQ(SH(out, "echo moved > /tmp/m"), 0);
    CHECK_EQ(RUNG(out, "mv", "/tmp/m", "/opt/XSoft/etc/m"), 0);
    CHECK_STREQ(out, "");
    CHECK(host_exists("data/root/opt/XSoft/etc/m"));
    CHECK(!host_exists("run/tmp/m"));
    CHECK_EQ(RUNG(out, "mkdir", "-p", "/opt/XSoft/new/dir"), 0);
    CHECK_EQ(RUNG(out, "touch", "/opt/XSoft/new/dir/f"), 0);
    CHECK_EQ(RUNG(out, "chmod", "600", "/opt/XSoft/new/dir/f"), 0);
    CHECK_EQ(RUNG(out, "ls", "-l", "/opt/XSoft/new/dir/f"), 0);
    CHECK(strncmp(out, "-rw-------", 10) == 0);
    CHECK_EQ(RUNG(out, "ln", "-s", "dir/f", "/opt/XSoft/new/l"), 0);
    CHECK_EQ(RUNG(out, "ls", "-l", "/opt/XSoft/new/l"), 0);
    CHECK(strstr(out, "/opt/XSoft/new/l -> dir/f") != NULL);
    CHECK_EQ(RUNG(out, "rm", "-rf", "/opt/XSoft/new"), 0);
    CHECK_EQ(RUNG(out, "ls", "/opt/XSoft"), 0);
    CHECK(!strstr(out, "new"));
}

TEST(solaris_commands)
{
    char out[4096];
    CHECK_EQ(RUNG(out, "uname", "-a"), 0);
    CHECK(strncmp(out, "SunOS ", 6) == 0 && strstr(out, " 5.6 Generic_105181-05 sun4u sparc SUNW,Ultra-1\n"));
    CHECK_EQ(RUNG(out, "uname"), 0);
    CHECK_STREQ(out, "SunOS\n");
    CHECK_EQ(RUNG(out, "uname", "-r"), 0);
    CHECK_STREQ(out, "5.6\n");
    /* xnstime sets the clock with "date mmddHHMMyyyy": accepted, the clock stays */
    CHECK_EQ(RUNG(out, "date", "121117302026"), 0);
    CHECK(strlen(out) > 10);
    CHECK_EQ(RUNG(out, "echo", "a\\tb\\c"), 0);
    CHECK_STREQ(out, "a\tb");
    CHECK_EQ(RUNG(out, "ps", "-f"), 0);
    CHECK(strncmp(out, "     UID   PID  PPID  C    STIME TTY      TIME CMD\n", 50) == 0);
    CHECK_EQ(RUNG(out, "rsh", "somehost", "ls"), 1);
    CHECK_EQ(RUNG(out, "banner", "OK"), 0);
    CHECK(strchr(out, '#') != NULL);
}

TEST(commands_run_through_the_view)
{
    /* the shell runs its commands through the session's exec dispatch: /bin and /usr/bin
       are links to gvsh, scripts get the guest's /bin/sh */
    char out[8192];
    CHECK_EQ(SH(out, "cd /opt/XSoft/etc; /bin/pwd; pwd; /usr/bin/pwd"), 0);
    CHECK_STREQ(out, "/opt/XSoft/etc\n/opt/XSoft/etc\n/opt/XSoft/etc\n");
    CHECK_EQ(SH(out, "cat /opt/XSoft/etc/conf | sed s/conf/CONF/ | /bin/cat"), 0);
    CHECK_STREQ(out, "CONF\n");
    CHECK_EQ(SH(out, "/opt/XSoft/bin/script.sh"), 0);
    CHECK_STREQ(out, "hi\n");
    CHECK_EQ(SH(out, "cd /opt/XSoft/bin && ./script.sh && PATH=/opt/XSoft/bin:$PATH script.sh"), 0);
    CHECK_STREQ(out, "hi\nhi\n");
    CHECK_EQ(SH(out, "/opt/XSoft/bin/plain"), 0);
    CHECK_STREQ(out, "plain\n");
    /* a script sees the guest's working directory */
    fx_write(lfp(&F, "data/root/opt/XSoft/bin/where"), "#!/bin/sh\npwd\n/bin/pwd\n");
    chmod(lfp(&F, "data/root/opt/XSoft/bin/where"), 0755);
    CHECK_EQ(SH(out, "cd /opt/XSoft/etc && /opt/XSoft/bin/where"), 0);
    CHECK_STREQ(out, "/opt/XSoft/etc\n/opt/XSoft/etc\n");
    /* the guest has no C shell, and no host program stands in for a missing command */
    CHECK(SH(out, "/opt/XSoft/bin/cscript") != 0);
    CHECK(!strstr(out, "hi"));
    CHECK_EQ(SH(out, "xhost +localhost; echo $?"), 0);
    CHECK_STREQ(out, "sh: 1: xhost: not found\n127\n");
    CHECK_EQ(SH(out, "/usr/openwin/bin/xhost +localhost >/dev/null 2>&1; echo $?"), 0);
    CHECK_STREQ(out, "127\n");
    /* Solaris commands under their paths */
    CHECK_EQ(SH(out, "echo one | line; echo two | /usr/bin/line; /usr/ucb/echo three"), 0);
    CHECK_STREQ(out, "one\ntwo\nthree\n");
    CHECK_EQ(SH(out, "ps -f | cut -c1-20 | head -1"), 0);
    CHECK_STREQ(out, "     UID   PID  PPID\n");
}

TEST(xerox_command_lines)
{
    /* command lines Xerox's programs and scripts run (sh -c) */
    char out[8192];
    CHECK_EQ(SH(out, "/usr/sbin/swap -s | /usr/bin/awk '{print substr($11,1,length($11)-1)}' > /tmp/.SWAP; cat /tmp/.SWAP"), 0);
    CHECK(out[0] >= '0' && out[0] <= '9' && strspn(out, "0123456789") == strlen(out) - 1);
    CHECK_EQ(SH(out, "swap -s"), 0);
    CHECK(strncmp(out, "total: ", 7) == 0 && strstr(out, "k available\n"));
    CHECK_EQ(SH(out, "date 121117302026 >/dev/null; echo $?; date 12111628126 >/dev/null; echo $?"), 0);
    CHECK_STREQ(out, "0\n0\n");
    CHECK_EQ(SH(out, "set -- `uname -a`; echo $1 $3; uname -n | wc -l"), 0);
    CHECK(strncmp(out, "SunOS 5.6\n", 10) == 0 && strstr(out + 10, "1\n"));
    /* XWSScript: "set -- $line" over ps -f, the owner and the process number */
    CHECK_EQ(SH(out, "ps -f | cut -c1-20 | while read u p rest; do echo \"$u\"; break; done"), 0);
    CHECK_STREQ(out, "UID\n");
}

TEST(startgvx)
{
    /* the Bourne shell version of startgvx (overlay/port-root) runs gvx with its switches,
       DISPLAY, the licence file and the library path set */
    char out[8192], src[PATH_MAX];
    snprintf(src, sizeof src, "%s", "overlay/port-root/opt/XSoft/GVX/bin/startgvx");
    lf_copy(src, lfp(&F, "data/root/opt/XSoft/GVX/bin/startgvx"), 0755);
    fx_write(lfp(&F, "data/root/opt/XSoft/bin/gvx"),
             "#!/bin/sh\necho \"gvx $*\"\necho \"$DISPLAY $LM_LICENSE_FILE $LD_LIBRARY_PATH\"\n");
    chmod(lfp(&F, "data/root/opt/XSoft/bin/gvx"), 0755);
    CHECK_EQ(SH(out, "unset DISPLAY LM_LICENSE_FILE LD_LIBRARY_PATH OPENWINHOME; /opt/XSoft/GVX/bin/startgvx -x -y"), 0);
    CHECK_STREQ(out, "gvx -x -y\nunix:0 /opt/XSoft/License/license.dat /usr/openwin/lib\n");
    CHECK_EQ(SH(out, "DISPLAY=host:5 OPENWINHOME=/ow LM_LICENSE_FILE=/l /opt/XSoft/GVX/bin/startgvx"), 0);
    CHECK_STREQ(out, "gvx \nhost:5 /l:/opt/XSoft/License/license.dat /ow/lib\n");
}

TEST(online_help)
{
    /* GlobalView's Online Help button runs /online/online (EXECUTE UNIX), a C shell script
       in Xerox's release, and the SDS help /nal/nal is one too; the guest has no C shell, so
       their Bourne shell versions (overlay/port-root) run the KnowledgeSet reader with LANG
       C, KRSM_PATHS and the help directory first in PATH */
    static const char *const help[] = {"online", "nal"};
    for (int i = 0; i < 2; i++) {
        char out[8192], src[128], rel[128], cmd[128], want[128], link[64];
        snprintf(src, sizeof src, "overlay/port-root/opt/XSoft/%s/%s", help[i], help[i]);
        snprintf(rel, sizeof rel, "data/root/opt/XSoft/%s/%s", help[i], help[i]);
        lf_copy(src, lfp(&F, rel), 0755);
        snprintf(rel, sizeof rel, "data/root/opt/XSoft/%s/bin/krsm", help[i]);
        fx_write(lfp(&F, rel), "#!/bin/sh\necho \"krsm $# $*\"\necho \"$LANG $KRSM_PATHS ${PATH%%:*}\"\n");
        chmod(lfp(&F, rel), 0755);
        snprintf(link, sizeof link, "opt/XSoft/%s", help[i]);
        snprintf(rel, sizeof rel, "data/root/%s", help[i]);
        unlink(lfp(&F, rel));
        CHECK(symlink(link, lfp(&F, rel)) == 0);
        snprintf(cmd, sizeof cmd, "LANG=de /%s/%s -a 'b c'", help[i], help[i]);
        CHECK_EQ(SH(out, cmd), 0);
        snprintf(want, sizeof want, "krsm 2 -a b c\nC /%s /%s\n", help[i], help[i]);
        CHECK_STREQ(out, want);
    }
}

TEST(outside_a_session)
{
    /* without GVX_SESSION gvsh is a plain shell on the host's files */
    char out[4096], cmd[PATH_MAX + 64];
    snprintf(cmd, sizeof cmd, "cd %s/releases/r1/root/opt/XSoft/etc && cat conf && pwd", F.home);
    CHECK_EQ(runv(0, NULL, out, sizeof out, (const char *const[]){"sh", "-c", cmd, NULL}), 0);
    char want[PATH_MAX + 32];
    snprintf(want, sizeof want, "conf\n%s/releases/r1/root/opt/XSoft/etc\n", F.home);
    CHECK_STREQ(out, want);
}

/* lp, lpstat, cancel: lp hands the guest's files to the release's gvxprintd lp (here a
   stand-in that shows what it gets) on its standard input */
TEST(lp_commands)
{
    char out[4096];
    fx_write(lfp(&F, "releases/r1/port-services/bin/gvxprintd"), "#!/bin/sh\necho \"args: $*\"\ncat\n");
    chmod(lfp(&F, "releases/r1/port-services/bin/gvxprintd"), 0755);
    CHECK_EQ(RUNG(out, "lp", "-c", "-d", "GlobalView_PDF", "-n1", "/opt/XSoft/etc/conf", "/opt/XSoft/etc/conf"), 0);
    CHECK_STREQ(out, "args: lp -c -d GlobalView_PDF -n1\nconf\nconf\n");
    CHECK_EQ(SH(out, "echo job | lp -t title"), 0);
    CHECK_STREQ(out, "args: lp -t title\njob\n");
    CHECK_EQ(RUNG(out, "lp", "/opt/XSoft/etc/nosuch"), 1);
    CHECK_STREQ(out, "UX:lp: ERROR: Cannot access the file /opt/XSoft/etc/nosuch\n");
    CHECK_EQ(RUNG(out, "lpstat", "-d"), 0);
    CHECK_STREQ(out, "system default destination: GlobalView_PDF\n");
    CHECK_EQ(RUNG(out, "lpstat"), 0);
    CHECK_STREQ(out, "");
    CHECK_EQ(RUNG(out, "cancel", "GlobalView_PDF-1"), 1);
}

int main(void)
{
    if (!realpath(GVSH_BIN, gvsh)) { perror(GVSH_BIN); return 2; }
    lf_init(&F, 1);
    RUN(shell_builtins_see_the_view);
    RUN(failing_cd_ends_the_shell);
    RUN(redirections_go_to_the_session);
    RUN(commands);
    RUN(copies_and_removals);
    RUN(solaris_commands);
    RUN(commands_run_through_the_view);
    RUN(xerox_command_lines);
    RUN(startgvx);
    RUN(online_help);
    RUN(outside_a_session);
    RUN(lp_commands);
    lf_cleanup(&F);
    return harness_done();
}
