/* test_expose.c - GlobalView's two readers of Expose events stay in step (runtime/rt_expose.h;
 * the cause of windows left blank by a fast resize). */
#include "harness.h"
#include "../../runtime/rt_expose.h"

static rt_expose_t x;

/* an Expose of window win at x, y; count more to come */
static const uint32_t *ev(uint32_t serial, uint32_t win, uint32_t ex, uint32_t ey, uint32_t count)
{
    static uint32_t e[RT_EXPOSE_WORDS];
    const uint32_t v[RT_EXPOSE_WORDS] = {12, serial, 0, 0x1000, win, ex, ey, 100, 50, count};
    memcpy(e, v, sizeof e);
    return e;
}

TEST(each_event_counts_those_after_it)
{
    memset(&x, 0, sizeof x);
    CHECK_EQ(rt_expose_announce(&x, ev(1, 1, 0, 0, 1)), 1);
    CHECK_EQ(rt_expose_announce(&x, ev(1, 1, 0, 9, 0)), 2);
    CHECK_EQ(rt_expose_handle(&x, ev(1, 1, 0, 0, 1)), 1);
    CHECK_EQ(rt_expose_handle(&x, ev(1, 1, 0, 9, 0)), 0);
}

/* the steps of a resize: the same events again and again, under one serial number */
TEST(equal_events_are_matched_one_to_one)
{
    memset(&x, 0, sizeof x);
    for (int i = 0; i < 50; i++) {
        rt_expose_announce(&x, ev(7, 1, 0, 0, 1));
        rt_expose_announce(&x, ev(7, 1, 0, 25, 0));
    }
    for (int i = 0; i < 50; i++) {
        CHECK_EQ(rt_expose_handle(&x, ev(7, 1, 0, 0, 1)), 99 - 2 * i);
        CHECK_EQ(rt_expose_handle(&x, ev(7, 1, 0, 25, 0)), 98 - 2 * i);   /* 0 for the last only */
    }
}

TEST(the_foreground_ahead_waits_for_its_event)
{
    memset(&x, 0, sizeof x);
    CHECK_EQ(rt_expose_handle(&x, ev(1, 2, 0, 0, 0)), -1);
    CHECK(rt_expose_announce(&x, ev(1, 1, 0, 0, 0)) > 0);   /* one it does not handle: no wake-up */
    CHECK_EQ(rt_expose_announce(&x, ev(1, 2, 0, 0, 0)), 0);
    CHECK_EQ(rt_expose_announce(&x, ev(1, 3, 0, 0, 0)), 1); /* before the foreground runs */
    CHECK_EQ(rt_expose_waited(&x), 1);
    CHECK_EQ(rt_expose_handle(&x, ev(1, 3, 0, 0, 0)), 0);
}

TEST(a_timeout_lets_the_foreground_repaint)
{
    memset(&x, 0, sizeof x);
    CHECK_EQ(rt_expose_handle(&x, ev(1, 2, 0, 0, 0)), -1);
    CHECK_EQ(rt_expose_waited(&x), 0);
    CHECK_EQ(rt_expose_announce(&x, ev(2, 2, 0, 0, 0)), 1);
    CHECK_EQ(rt_expose_handle(&x, ev(2, 2, 0, 0, 0)), 0);
}

/* events announced that the foreground never gets are passed over */
TEST(events_of_others_are_skipped)
{
    memset(&x, 0, sizeof x);
    for (uint32_t i = 0; i < 3 * RT_EXPOSE_RING; i++) rt_expose_announce(&x, ev(i, 1, 0, 0, 0));
    rt_expose_announce(&x, ev(5, 2, 0, 0, 0));
    CHECK_EQ(rt_expose_handle(&x, ev(5, 2, 0, 0, 0)), 0);
}

int main(void)
{
    RUN(each_event_counts_those_after_it);
    RUN(equal_events_are_matched_one_to_one);
    RUN(the_foreground_ahead_waits_for_its_event);
    RUN(a_timeout_lets_the_foreground_repaint);
    RUN(events_of_others_are_skipped);
    return harness_done();
}
