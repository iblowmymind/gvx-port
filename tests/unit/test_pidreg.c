/* test_pidreg.c - the session's process registry (vfs/pidreg.c) */
#include "harness.h"
#include "pidreg.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <dirent.h>

static char dir[512];

TEST(start_time)
{
    unsigned long long a, b;
    CHECK(gvx_pid_start_time(getpid(), &a) == 0);
    CHECK(gvx_pid_start_time(getpid(), &b) == 0);
    CHECK_EQ(a, b);
    CHECK(gvx_pid_start_time(999999999, &a) < 0);
}

TEST(register_and_signal)
{
    int p[2];
    REQUIRE(pipe(p) == 0);
    pid_t c = fork();
    if (c == 0) {
        close(p[0]);
        if (gvx_pid_register(dir, getpid()) < 0) _exit(1);
        if (write(p[1], "r", 1) != 1) _exit(1);
        for (;;) pause();
    }
    close(p[1]);
    char ch;
    REQUIRE(read(p[0], &ch, 1) == 1);
    close(p[0]);
    CHECK(gvx_pid_alive(dir, c));
    /* the caller itself is never signalled */
    REQUIRE(gvx_pid_register(dir, getpid()) == 0);
    CHECK_EQ(gvx_pid_signal_all(dir, SIGKILL), 1);
    int st;
    CHECK_EQ(waitpid(c, &st, 0), c);
    CHECK(WIFSIGNALED(st));
    /* gone: the next pass drops its entry */
    CHECK_EQ(gvx_pid_signal_all(dir, 0), 0);
    char f[700];
    snprintf(f, sizeof f, "%s/%d", dir, (int)c);
    struct stat sb;
    CHECK(stat(f, &sb) < 0);
    gvx_pid_unregister(dir, getpid());
    snprintf(f, sizeof f, "%s/%d", dir, (int)getpid());
    CHECK(stat(f, &sb) < 0);
}

TEST(stale_entry_is_not_another_process)
{
    /* an entry with the wrong start time names a process that is not ours */
    char f[700];
    snprintf(f, sizeof f, "%s/%d", dir, (int)getppid());
    FILE *o = fopen(f, "w");
    REQUIRE(o);
    fputs("1\n", o);
    fclose(o);
    CHECK(!gvx_pid_alive(dir, getppid()));
    CHECK_EQ(gvx_pid_signal_all(dir, SIGTERM), 0);
    struct stat sb;
    CHECK(stat(f, &sb) < 0);
}

static void reap_all(void)
{
    while (waitpid(-1, NULL, WNOHANG) > 0) { }
}

/* a child that tells the parent (over p) once it is set up */
static void ready(int fd)
{
    if (write(fd, "r", 1) != 1) _exit(1);
    close(fd);
}

TEST(end_all)
{
    int p[2];
    REQUIRE(pipe(p) == 0);
    /* 1: registered, ignores SIGTERM */
    pid_t a = fork();
    if (a == 0) {
        close(p[0]);
        signal(SIGTERM, SIG_IGN);
        if (gvx_pid_register(dir, getpid()) < 0) _exit(1);
        ready(p[1]);
        for (;;) pause();
    }
    /* 2: double fork, the grandchild registers itself and outlives its parent */
    pid_t b = fork();
    if (b == 0) {
        close(p[0]);
        pid_t g = fork();
        if (g == 0) {
            if (gvx_pid_register(dir, getpid()) < 0) _exit(1);
            ready(p[1]);
            for (;;) pause();
        }
        _exit(0);
    }
    /* 3: a service's process group, whose second process is not registered */
    pid_t c = fork();
    if (c == 0) {
        close(p[0]);
        setpgid(0, 0);
        pid_t g = fork();
        if (g == 0) { ready(p[1]); for (;;) pause(); }
        if (gvx_pid_register(dir, getpid()) < 0) _exit(1);
        for (;;) pause();
    }
    setpgid(c, c);
    close(p[1]);
    char ch;
    for (int i = 0; i < 3; i++) REQUIRE(read(p[0], &ch, 1) == 1);
    close(p[0]);
    CHECK(gvx_pid_alive(dir, a));
    pid_t groups[1] = {c};
    /* the caller is registered too, and is never signalled */
    REQUIRE(gvx_pid_register(dir, getpid()) == 0);
    CHECK_EQ(gvx_pid_end_all(dir, groups, 1, 300, reap_all), 0);
    reap_all();
    CHECK(kill(a, 0) < 0);
    CHECK(kill(-c, 0) < 0);
    CHECK_EQ(gvx_pid_signal_all(dir, 0), 0);
    /* only the caller's entry is left */
    char f[700];
    snprintf(f, sizeof f, "%s/%d", dir, (int)getpid());
    struct stat sb;
    CHECK(stat(f, &sb) == 0);
    gvx_pid_unregister(dir, getpid());
    int n = 0;
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) if (e->d_name[0] != '.') n++;
    if (d) closedir(d);
    CHECK_EQ(n, 0);
    (void)b;
}

int main(void)
{
    const char *t = getenv("TMPDIR");
    snprintf(dir, sizeof dir, "%s/gvxpids.XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    RUN(start_time);
    RUN(register_and_signal);
    RUN(stale_entry_is_not_another_process);
    RUN(end_all);
    char cmd[600];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
    if (system(cmd) != 0) return 2;
    return harness_done();
}
