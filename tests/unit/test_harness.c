/* test_harness.c - the harness checks itself (and the test target has something to run
   before the first component has tests of its own) */
#include "harness.h"

TEST(checks_pass)
{
    CHECK(1 + 1 == 2);
    CHECK_EQ(6 * 7, 42);
    CHECK_STREQ("gvx", "gvx");
}

TEST(failure_is_recorded)
{
    /* what a failing check does to the test's state, undone afterwards so that this test
       itself passes */
    HARNESS_FAIL("(expected failure, ignore this line)");
    int recorded = harness_cur_failed;
    harness_cur_failed = 0;
    CHECK_EQ(recorded, 1);
}

int main(void)
{
    RUN(checks_pass);
    RUN(failure_is_recorded);
    return harness_done();
}
