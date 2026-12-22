/* test_stdout.c - printed text and write(2) to descriptor 1 in the order Solaris gives
 * them (runtime/rt_stdout.h; the cause of the crash opening a file of another program). */
#include "harness.h"
#include "../../runtime/rt_stdout.h"
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* what WFWAutoRec does, with descriptor 1 on out: printf, then the raw answer, then exit */
static void child(int out, int unbuffered)
{
    pid_t p = fork();
    if (p == 0) {
        dup2(out, 1);
        if (unbuffered) setvbuf(stdout, NULL, _IONBF, 0);   /* the guest's setbuf(stdout, NULL) */
        fputs("rc = 502\n", stdout);
        rt_out_flush(stdout);
        if (write(1, "\0\0\037\140", 4) != 4) _exit(1);
        fflush(NULL);
        _exit(0);
    }
    int st = -1;
    waitpid(p, &st, 0);
    CHECK_EQ(st, 0);
}

TEST(pipe_gets_the_raw_answer_first)
{
    int p[2];
    char b[64];
    REQUIRE(pipe(p) == 0);
    child(p[1], 0);
    CHECK_EQ(read(p[0], b, sizeof b), 13);
    CHECK(!memcmp(b, "\0\0\037\140rc = 502\n", 13));
    /* a program that turned buffering off gets what it asked for */
    child(p[1], 1);
    CHECK_EQ(read(p[0], b, sizeof b), 13);
    CHECK(!memcmp(b, "rc = 502\n\0\0\037\140", 13));
    close(p[0]);
    close(p[1]);
}

TEST(log_file_gets_the_text_at_once)
{
    char name[1024], b[64];
    const char *t = getenv("TMPDIR");
    snprintf(name, sizeof name, "%s/stdout.XXXXXX", t ? t : ".");
    int fd = mkstemp(name);
    REQUIRE(fd >= 0);
    unlink(name);
    child(fd, 0);
    CHECK_EQ(pread(fd, b, sizeof b, 0), 13);
    CHECK(!memcmp(b, "rc = 502\n\0\0\037\140", 13));
    close(fd);
}

int main(void)
{
    RUN(pipe_gets_the_raw_answer_first);
    RUN(log_file_gets_the_text_at_once);
    return harness_done();
}
