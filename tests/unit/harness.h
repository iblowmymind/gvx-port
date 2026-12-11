/* harness.h - the assert-style test harness every C test of gvx-port uses.
 *
 *   #include "harness.h"
 *   TEST(name) { CHECK(x == 1); CHECK_EQ(a, b); CHECK_STREQ(s, "x"); }
 *   int main(int argc, char **argv) { RUN(name); return harness_done(); }
 *
 * No framework dependency: one header, plain C99.  A failed check prints the file, line
 * and expression and marks the running test failed; the test goes on (later checks may
 * say more).  harness_done() prints a summary and returns the exit status for main().
 * The environment variable TEST_ONLY=<name> runs only the test with that name.
 */
#ifndef GVX_TEST_HARNESS_H
#define GVX_TEST_HARNESS_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int harness_tests, harness_failed_tests, harness_checks, harness_cur_failed;
static const char *harness_cur = "";

#define TEST(name) static void test_##name(void)

#define RUN(name) do { \
        const char *only_ = getenv("TEST_ONLY"); \
        if (only_ && *only_ && strcmp(only_, #name)) break; \
        harness_cur = #name; harness_cur_failed = 0; harness_tests++; \
        test_##name(); \
        if (harness_cur_failed) { harness_failed_tests++; fprintf(stderr, "FAIL %s\n", #name); } \
        else if (getenv("TEST_VERBOSE")) fprintf(stderr, "ok   %s\n", #name); \
    } while (0)

#define HARNESS_FAIL(...) do { \
        harness_cur_failed = 1; \
        fprintf(stderr, "%s:%d: %s: ", __FILE__, __LINE__, harness_cur); \
        fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); \
    } while (0)

#define CHECK(e) do { harness_checks++; if (!(e)) HARNESS_FAIL("CHECK(%s) failed", #e); } while (0)
#define CHECK_EQ(a, b) do { long long a_ = (long long)(a), b_ = (long long)(b); harness_checks++; \
        if (a_ != b_) HARNESS_FAIL("CHECK_EQ(%s, %s): %lld != %lld", #a, #b, a_, b_); } while (0)
#define CHECK_STREQ(a, b) do { const char *a_ = (a), *b_ = (b); harness_checks++; \
        if (!a_ || !b_ || strcmp(a_, b_)) HARNESS_FAIL("CHECK_STREQ(%s, %s): \"%s\" != \"%s\"", #a, #b, \
                                                         a_ ? a_ : "(null)", b_ ? b_ : "(null)"); } while (0)
/* a check whose failure makes the rest of the test meaningless */
#define REQUIRE(e) do { harness_checks++; if (!(e)) { HARNESS_FAIL("REQUIRE(%s) failed", #e); return; } } while (0)

static int harness_done(void)
{
    fprintf(stderr, "%s: %d tests, %d checks, %d failed\n", harness_failed_tests ? "FAILED" : "passed",
            harness_tests, harness_checks, harness_failed_tests);
    return harness_failed_tests ? 1 : 0;
}
#endif
