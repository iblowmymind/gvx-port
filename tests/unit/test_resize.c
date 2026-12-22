/* test_resize.c - GlobalView's bookkeeping of a resize (runtime/rt_resize.h; the cause of inner
 * windows left at an old size, and of a display that stood still for seconds). */
#include "harness.h"
#include "../../runtime/rt_resize.h"

static int newer(int x, int y, int w, int h, int bx, int by, int bw, int bh)
{
    const uint32_t t[4] = {(uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h};
    const uint32_t b[4] = {(uint32_t)bx, (uint32_t)by, (uint32_t)bw, (uint32_t)bh};
    return rt_resize_newer(t, b);
}

TEST(a_box_that_was_reported_is_done)
{
    CHECK_EQ(newer(1, 25, 1073, 627, 1, 25, 1073, 627), 0);
    CHECK_EQ(newer(-371, -189, 1125, 808, -371, -189, 1125, 808), 0);
}

TEST(no_box_set_is_not_newer)
{
    CHECK_EQ(newer(0, 0, 0, 0, 1, 25, 1073, 627), 0);
}

/* the frame went on to 1087x648 before the inner window's 1073x627 was reported */
TEST(another_box_than_the_reported_one_is_kept)
{
    CHECK_EQ(newer(1, 25, 1085, 622, 1, 25, 1073, 627), 1);
    CHECK_EQ(newer(1061, 0, 12, 615, 1027, 0, 12, 615), 1);     /* moved only */
    CHECK_EQ(newer(0, 615, 1061, 12, 0, 630, 1061, 12), 1);
}

/* what X makes of a box must count as that box, or it would be asked for without end */
TEST(limits_of_the_request_do_not_make_a_box_newer)
{
    CHECK_EQ(newer(0, 0, 0, -5, 0, 0, 1, 1), 0);
    CHECK_EQ(newer(0, -40000, 1280, 30000, 0, -32145, 1280, 30000), 0);
    CHECK_EQ(newer(-65535, 0, 10, 10, 1, 0, 10, 10), 0);        /* 16 bits in the protocol */
}

TEST(a_wait_that_saw_an_unlocking_has_not_timed_out)
{
    CHECK_EQ(rt_resize_timed_out(0, 7, 7), 0);      /* unlocked */
    CHECK_EQ(rt_resize_timed_out(0, 8, 7), 0);
    CHECK_EQ(rt_resize_timed_out(1, 8, 7), 0);      /* unlocked, and locked again since */
    CHECK_EQ(rt_resize_timed_out(1, 7, 7), 1);
    CHECK_EQ(rt_resize_timed_out(1, 0, 0xffffffffu), 0);
}

int main(void)
{
    RUN(a_box_that_was_reported_is_done);
    RUN(no_box_set_is_not_newer);
    RUN(another_box_than_the_reported_one_is_kept);
    RUN(limits_of_the_request_do_not_make_a_box_newer);
    RUN(a_wait_that_saw_an_unlocking_has_not_timed_out);
    return harness_done();
}
