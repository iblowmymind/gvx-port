/* test_keyboard.c - gvxctl's keyboard description generator (gvxctl/keyboard.c).
 *
 * The fixtures in tests/fixtures/keyboard are made-up descriptions in the format of
 * GlobalView's bwsdata/<name>Keyboard.data: pc101.data with IBM AIX keycodes (decimal), and
 * type5.data with Sun keycodes (hex, CR LF line ends).  The golden outputs
 * pc101-evdev.data, pc101-xquartz.data and crlf-evdev.data are what the generator's
 * Python predecessor (tools/mkkeyboard.py) wrote for them, with its first line naming
 * gvxctl instead.  On GlobalView's own IBMUS101 and SunType5 files the two gave the same
 * output (checked when the generator moved into gvxctl).
 */
#include "harness.h"
#include "gvxctl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIXTURES "tests/fixtures/keyboard"

static char *slurp(const char *name, size_t *n)
{
    char p[512];
    snprintf(p, sizeof p, "%s/%s", FIXTURES, name);
    FILE *f = fopen(p, "rb");
    if (!f) { perror(p); exit(2); }
    size_t cap = 1 << 16;
    char *b = malloc(cap + 1);
    *n = fread(b, 1, cap, f);
    b[*n] = 0;
    fclose(f);
    return b;
}

static void golden(const char *src, const char *typing, int xq, const char *want_file, const char *want_msg)
{
    struct gvx_kbd_in in = {0};
    size_t gn;
    in.src = slurp(src, &in.src_len);
    in.src_name = src;
    if (typing) {
        in.typing = slurp(typing, &in.typing_len);
        in.typing_name = typing;
    }
    in.xquartz = xq;
    char *out = NULL, msg[512];
    size_t on = 0;
    char *want = slurp(want_file, &gn);
    REQUIRE(gvx_keyboard(&in, &out, &on, msg, sizeof msg) == 0);
    CHECK_EQ(on, gn);
    CHECK(on == gn && !memcmp(out, want, gn));
    if (on != gn || memcmp(out, want, gn)) {
        size_t i = 0;
        while (i < on && i < gn && out[i] == want[i]) i++;
        fprintf(stderr, "  %s differs at byte %zu: \"%.60s\"\n", want_file, i, out + i);
    }
    CHECK_STREQ(msg, want_msg);
    free(out);
    free(want);
    free((char *)in.src);
    free((char *)in.typing);
}

TEST(evdev_with_typing_block)
{
    golden("pc101.data", "type5.data", 0, "pc101-evdev.data", "59 keys mapped, 1 without a target key: HOLE7C");
}

TEST(xquartz_with_typing_block)
{
    golden("pc101.data", "type5.data", 1, "pc101-xquartz.data", "58 keys mapped, 1 without a target key: HOLE7C");
}

TEST(crlf_without_typing_file)
{
    golden("crlf.data", NULL, 0, "crlf-evdev.data", "57 keys mapped, 0 without a target key: ");
}

TEST(errors)
{
    struct gvx_kbd_in in = {0};
    char *out = NULL, msg[512];
    size_t on;
    const char *nosoft = "[Header]\nLayoutID: 0\n[Keyboard Mapping]\nTF1: 120\n";
    in.src = nosoft;
    in.src_len = strlen(nosoft);
    in.src_name = "x.data";
    CHECK_EQ(gvx_keyboard(&in, &out, &on, msg, sizeof msg), -1);
    CHECK(strstr(msg, "[SoftKeys]") != NULL);
    /* a key the modern layout binds already bound by the vendor file to the same keycode */
    const char *clash = "[SoftKeys]\n[Mouse Buttons]\n[Keyboard Mapping]\nSTOP: 118\n";
    in.src = clash;
    in.src_len = strlen(clash);
    CHECK_EQ(gvx_keyboard(&in, &out, &on, msg, sizeof msg), -1);
    CHECK(strstr(msg, "conflicts with STOP") != NULL);
}

int main(void)
{
    RUN(evdev_with_typing_block);
    RUN(xquartz_with_typing_block);
    RUN(crlf_without_typing_file);
    RUN(errors);
    return harness_done();
}
