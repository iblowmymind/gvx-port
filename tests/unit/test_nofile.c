/* test_nofile.c - the runtime's own descriptors are outside the guest's limit
 * (runtime/rt_nofile.h; the cause of the Clearinghouse start failure). */
#include "harness.h"
#include "../../runtime/rt_nofile.h"
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#define GUEST 32
#define RESERVED 64

static int depth;

static int fill(void)
{
    int n = 0, fd;
    while ((fd = open("/dev/null", O_RDONLY)) >= 0) n++;
    return errno == EMFILE ? n : -1;
}

TEST(lift_gives_room_above_a_full_guest_table)
{
    struct rlimit rl;
    REQUIRE(getrlimit(RLIMIT_NOFILE, &rl) == 0);
    REQUIRE(rl.rlim_max == RLIM_INFINITY || rl.rlim_max >= RESERVED);
    rl.rlim_cur = GUEST;
    REQUIRE(setrlimit(RLIMIT_NOFILE, &rl) == 0);
    CHECK(fill() > 0);
    CHECK_EQ(open("/dev/null", O_RDONLY), -1);
    CHECK_EQ(errno, EMFILE);
    /* lifted: the runtime gets its descriptor, above the guest's limit */
    rt_nofile_lift_impl(&depth, 1, GUEST, RESERVED);
    rt_nofile_lift_impl(&depth, 1, GUEST, RESERVED);    /* nested */
    int fd = open("/dev/null", O_RDONLY);
    CHECK(fd >= GUEST);
    rt_nofile_lift_impl(&depth, 0, GUEST, RESERVED);
    REQUIRE(getrlimit(RLIMIT_NOFILE, &rl) == 0);
    CHECK_EQ(rl.rlim_cur, RESERVED);                     /* still lifted: one level left */
    int fd2 = open("/dev/null", O_RDONLY);
    CHECK(fd2 >= 0);
    rt_nofile_lift_impl(&depth, 0, GUEST, RESERVED);
    REQUIRE(getrlimit(RLIMIT_NOFILE, &rl) == 0);
    CHECK_EQ(rl.rlim_cur, GUEST);
    CHECK_EQ(depth, 0);
    close(fd);
    close(fd2);
    /* the guest's own table is as full as before */
    CHECK_EQ(open("/dev/null", O_RDONLY), -1);
    CHECK_EQ(errno, EMFILE);
}

int main(void)
{
    RUN(lift_gives_room_above_a_full_guest_table);
    return harness_done();
}
