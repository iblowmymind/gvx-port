/* test_printd.c - gvxprintd: PCL jobs to pages and PDF (printd/pcl.c), Type 1 fonts in
 * PostScript jobs (printd/psfont.c), and the program's render and lp commands.
 *
 * The PCL fixtures are built here, a command at a time, the way GlobalView's LaserJet
 * driver sends them; the PDFs are checked for their structure (header, objects where the
 * cross-reference table says, page tree, media boxes) and their images decoded again. */
#include "harness.h"
#include "pcl.h"
#include "psfont.h"
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

static char TMP[256];

/* ------------------------------------------------------------------ building PCL */
typedef struct { uint8_t *p; size_t n, cap; } buf;
static void put(buf *b, const void *d, size_t n)
{
    if (b->n + n > b->cap) { b->cap = (b->n + n) * 2 + 64; b->p = realloc(b->p, b->cap); }
    memcpy(b->p + b->n, d, n);
    b->n += n;
}
static void cmd(buf *b, const char *fmt, ...)
{
    char s[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(s + 1, sizeof s - 1, fmt, ap);
    va_end(ap);
    s[0] = 0x1b;
    put(b, s, (size_t)n + 1);
}
static void txt(buf *b, const char *s) { put(b, s, strlen(s)); }

/* a raster row: ESC *b#W and the data */
static void row(buf *b, const uint8_t *d, size_t n) { cmd(b, "*b%zuW", n); put(b, d, n); }

static int px(const struct pcl_page *g, int x, int y)
{
    return x >= 0 && y >= 0 && x < g->w && y < g->h && (g->bits[(size_t)y * g->stride + x / 8] & (0x80 >> (x % 8)));
}
static long ink(const struct pcl_page *g)
{
    long n = 0;
    for (size_t i = 0; i < (size_t)g->stride * g->h; i++) n += __builtin_popcount(g->bits[i]);
    return n;
}

static int render(buf *b, int paper, struct pcl_doc *d)
{
    memset(d, 0, sizeof *d);
    return pcl_render(b->p, b->n, paper, d);
}

/* ------------------------------------------------------------------ the interpreter */
TEST(empty_job_is_one_blank_page)
{
    buf b = {0};
    cmd(&b, "E");
    struct pcl_doc d;
    REQUIRE(render(&b, 2, &d) == 0);
    REQUIRE(d.npages == 1);
    CHECK_EQ(d.pages[0].w, 2550);
    CHECK_EQ(d.pages[0].h, 3300);
    CHECK_EQ(ink(&d.pages[0]), 0);
    pcl_free(&d);
    free(b.p);
}

/* one raster block, at 300 dpi, uncompressed: the bits land where the cursor is */
TEST(raster_uncompressed)
{
    buf b = {0};
    cmd(&b, "E");
    cmd(&b, "*t300R");
    cmd(&b, "*p100x200Y");
    cmd(&b, "*r1A");
    uint8_t r1[] = {0xff, 0x00, 0x81};
    row(&b, r1, 3);
    row(&b, r1, 3);
    cmd(&b, "*rB");
    struct pcl_doc d;
    REQUIRE(render(&b, 2, &d) == 0);
    REQUIRE(d.npages == 1);
    const struct pcl_page *g = &d.pages[0];
    CHECK(px(g, 100, 200) && px(g, 107, 200) && !px(g, 108, 200));
    CHECK(px(g, 116, 200) && px(g, 123, 201) && !px(g, 117, 200));
    CHECK(!px(g, 100, 202) && !px(g, 99, 200));
    CHECK_EQ(ink(g), 2 * 10);
    pcl_free(&d);
    free(b.p);
}

/* the default 75 dpi raster is scaled 4 times in both directions */
TEST(raster_scaled)
{
    buf b = {0};
    cmd(&b, "E");
    cmd(&b, "*p0x0Y");
    cmd(&b, "*r0A");
    uint8_t r[] = {0x80};
    row(&b, r, 1);
    struct pcl_doc d;
    REQUIRE(render(&b, 2, &d) == 0);
    const struct pcl_page *g = &d.pages[0];
    CHECK(px(g, 0, 0) && px(g, 3, 3) && !px(g, 4, 0) && !px(g, 0, 4));
    CHECK_EQ(ink(g), 16);
    pcl_free(&d);
    free(b.p);
}

/* compression methods 0, 1, 2, 3 and 9 give the same rows */
TEST(raster_compression)
{
    static const uint8_t rows[3][8] = {{0xf0, 0xf0, 0xf0, 0xf0, 0x00, 0x00, 0x12, 0x34},
                                       {0xf0, 0xf0, 0xf0, 0xf0, 0x00, 0xaa, 0x12, 0x34},
                                       {0x0f, 0xf0, 0xf0, 0xf0, 0x00, 0xaa, 0x12, 0x35}};
    struct pcl_doc ref = {0};
    long ref_ink = -1;
    for (int m = 0; m <= 4; m++) {
        int mode = (int[]){0, 1, 2, 3, 9}[m];
        buf b = {0};
        cmd(&b, "E");
        cmd(&b, "*t300R");
        cmd(&b, "*p8x8Y");
        cmd(&b, "*r1A");
        cmd(&b, "*b%dM", mode);
        if (mode == 0) for (int i = 0; i < 3; i++) row(&b, rows[i], 8);
        if (mode == 1) {        /* count-1, byte */
            uint8_t e[] = {3, 0xf0, 1, 0x00, 0, 0x12, 0, 0x34};
            row(&b, e, sizeof e);
            uint8_t e2[] = {3, 0xf0, 0, 0x00, 0, 0xaa, 0, 0x12, 0, 0x34};
            row(&b, e2, sizeof e2);
            uint8_t e3[] = {0, 0x0f, 2, 0xf0, 0, 0x00, 0, 0xaa, 0, 0x12, 0, 0x35};
            row(&b, e3, sizeof e3);
        }
        if (mode == 2) {        /* packbits: -(n-1) repeats, n-1 literals */
            uint8_t e[] = {0xfd, 0xf0, 0xff, 0x00, 1, 0x12, 0x34};
            row(&b, e, sizeof e);
            uint8_t e2[] = {0xfd, 0xf0, 3, 0x00, 0xaa, 0x12, 0x34};
            row(&b, e2, sizeof e2);
            uint8_t e3[] = {7, 0x0f, 0xf0, 0xf0, 0xf0, 0x00, 0xaa, 0x12, 0x35};
            row(&b, e3, sizeof e3);
        }
        if (mode == 3) {        /* delta row: (count-1)<<5 | offset, bytes */
            row(&b, rows[0], 0);                    /* (an empty first row: zeros) */
            uint8_t e1[] = {7 << 5 | 0, 0xf0, 0xf0, 0xf0, 0xf0, 0x00, 0x00, 0x12, 0x34};
            row(&b, e1, sizeof e1);
            uint8_t e2[] = {0 << 5 | 5, 0xaa};
            row(&b, e2, sizeof e2);
            uint8_t e3[] = {0 << 5 | 0, 0x0f, 0 << 5 | 6, 0x35};
            row(&b, e3, sizeof e3);
        }
        if (mode == 9) {        /* delta row with run lengths */
            row(&b, rows[0], 0);
            uint8_t e1[] = {0x80 | 0 << 5 | 2, 0xf0, 0x80 | 0 << 5 | 0, 0x00, 0x00 | 0 << 3 | 1, 0x12, 0x34};
            row(&b, e1, sizeof e1);
            uint8_t e2[] = {0x00 | 5 << 3 | 0, 0xaa};
            row(&b, e2, sizeof e2);
            uint8_t e3[] = {0x00 | 0 << 3 | 0, 0x0f, 0x00 | 6 << 3 | 0, 0x35};
            row(&b, e3, sizeof e3);
        }
        cmd(&b, "*rC");
        struct pcl_doc d;
        REQUIRE(render(&b, 2, &d) == 0);
        REQUIRE(d.npages == 1);
        const struct pcl_page *g = &d.pages[0];
        int y0 = mode == 3 || mode == 9 ? 9 : 8;    /* (the empty first row) */
        for (int r = 0; r < 3; r++)
            for (int i = 0; i < 8; i++) {
                uint8_t got = g->bits[(size_t)(y0 + r) * g->stride + 1 + i];
                if (got != rows[r][i]) HARNESS_FAIL("mode %d row %d byte %d: %#x, not %#x", mode, r, i, got, rows[r][i]);
            }
        if (ref_ink < 0) ref_ink = ink(g);
        else CHECK_EQ(ink(g), ref_ink);
        pcl_free(&d);
        free(b.p);
    }
    pcl_free(&ref);
}

/* a soft font: header, one bitmap character, selected by id, printed at the cursor with
   its baseline offset; the cursor advances by the character's delta x (quarter dots) */
static void download_font(buf *b, int id, int code, int w, int h, int top, int dx)
{
    cmd(b, "*c%dD", id);
    uint8_t hdr[64] = {0, 64};
    cmd(b, ")s%zuW", sizeof hdr);
    put(b, hdr, sizeof hdr);
    cmd(b, "*c%dE", code);
    int stride = (w + 7) / 8;
    uint8_t c[16] = {4, 0, 14, 1, 0, 0, 0, 0, (uint8_t)(top >> 8), (uint8_t)top, (uint8_t)(w >> 8), (uint8_t)w,
                     (uint8_t)(h >> 8), (uint8_t)h, (uint8_t)(dx >> 8), (uint8_t)dx};
    cmd(b, "(s%dW", 16 + stride * h);
    put(b, c, 16);
    for (int r = 0; r < h * stride; r++) put(b, "\xff", 1);
}

TEST(soft_font_text)
{
    buf b = {0};
    cmd(&b, "E");
    download_font(&b, 7, 'A', 8, 10, 10, 40);
    cmd(&b, "(7X");
    cmd(&b, "*p300x600Y");
    txt(&b, "AA B");
    struct pcl_doc d;
    REQUIRE(render(&b, 2, &d) == 0);
    REQUIRE(d.npages == 1);
    const struct pcl_page *g = &d.pages[0];
    CHECK(px(g, 300, 590) && px(g, 307, 599) && !px(g, 300, 600) && !px(g, 300, 589));
    CHECK(px(g, 310, 590) && !px(g, 309, 590));         /* delta x 40 quarter dots = 10 */
    CHECK_EQ(ink(g), 2 * 80);                          /* (space and B: no glyph, HMI) */
    pcl_free(&d);
    free(b.p);
}

/* rectangles: a black rule, a shaded fill (a grid as dense as the shade), white (nothing) */
TEST(rectangles)
{
    buf b = {0};
    cmd(&b, "E");
    cmd(&b, "*p100x100Y");
    cmd(&b, "*c50a10b0P");
    cmd(&b, "*p100x200Y");
    cmd(&b, "*c40a40b25g2P");
    cmd(&b, "*p100x400Y");
    cmd(&b, "*c40a40b1P");
    struct pcl_doc d;
    REQUIRE(render(&b, 2, &d) == 0);
    const struct pcl_page *g = &d.pages[0];
    CHECK(px(g, 100, 100) && px(g, 149, 109) && !px(g, 150, 100) && !px(g, 100, 110));
    CHECK(px(g, 100, 200) && !px(g, 101, 200) && px(g, 102, 202));     /* 25 %: every 2nd */
    CHECK_EQ(ink(g), 500 + 400);
    pcl_free(&d);
    free(b.p);
}

/* page size and orientation from the job; FF, ESC &l0H and ESC E eject */
TEST(pages_and_paper)
{
    buf b = {0};
    cmd(&b, "E");
    cmd(&b, "&l26A");
    cmd(&b, "*c10a10b0P");
    txt(&b, "\f");
    cmd(&b, "&l1O");
    cmd(&b, "*c10a10b0P");
    cmd(&b, "&l0H");
    txt(&b, "\f");                          /* a form feed with no page: nothing */
    cmd(&b, "*c0a0b0P");
    txt(&b, "\f");                          /* on a page with nothing on it: a blank page */
    cmd(&b, "&l3A");
    cmd(&b, "&l0O");
    cmd(&b, "*c10a10b0P");
    cmd(&b, "E");
    struct pcl_doc d;
    REQUIRE(render(&b, 2, &d) == 0);
    REQUIRE(d.npages == 4);
    CHECK(d.pages[0].w == 2480 && d.pages[0].h == 3507 && d.pages[0].paper == 26);
    CHECK(d.pages[1].w == 3507 && d.pages[1].h == 2480 && d.pages[1].orient == 1);
    CHECK(d.pages[2].w == 3507 && ink(&d.pages[2]) == 0);
    CHECK(d.pages[3].w == 2550 && d.pages[3].h == 4200);
    CHECK_STREQ(pcl_paper_name(26), "a4");
    CHECK_STREQ(pcl_paper_name(999), "letter");
    CHECK_EQ(pcl_paper_code("legal"), 3);
    CHECK_EQ(pcl_paper_code("folio"), -1);
    pcl_free(&d);
    free(b.p);
}

/* nonsense does not crash or run away: truncated commands, huge and negative values */
TEST(robust)
{
    buf b = {0};
    cmd(&b, "E");
    cmd(&b, "*p-99999999999999999999x99999999999999999999Y");
    cmd(&b, "*b-5W");
    cmd(&b, "*c99999999999a99999999999b0P");
    cmd(&b, "&k0H");
    txt(&b, "\t\b\x0e\x0fZ");
    cmd(&b, "*b3M");
    uint8_t junk[] = {0x1f, 0xff, 0xff, 0xff};
    row(&b, junk, sizeof junk);
    cmd(&b, "*b40W");                       /* the data runs past the end of the job */
    put(&b, "\x01\x02", 2);
    struct pcl_doc d;
    CHECK(render(&b, 2, &d) == 0);
    CHECK(d.npages >= 1);
    pcl_free(&d);
    for (size_t cut = 0; cut < b.n; cut++) {   /* every prefix of it */
        struct pcl_doc e = {0};
        CHECK(pcl_render(b.p, cut, 2, &e) == 0 && e.npages >= 1);
        pcl_free(&e);
    }
    free(b.p);
}

/* ------------------------------------------------------------------ PDF */
static size_t rle_decode(const uint8_t *d, size_t n, uint8_t *out, size_t cap)
{
    size_t i = 0, o = 0;
    while (i < n) {
        uint8_t l = d[i++];
        if (l == 128) return o;
        if (l < 128) { for (int k = 0; k <= l && i < n && o < cap; k++) out[o++] = d[i++]; }
        else { for (int k = 0; k < 257 - l && o < cap; k++) out[o++] = d[i]; i++; }
    }
    return (size_t)-1;      /* no EOD */
}

TEST(rle)
{
    uint8_t in[1000], enc[1100], dec[1000];
    for (int i = 0; i < 1000; i++) in[i] = (uint8_t)(i < 300 ? 0 : i < 400 ? i * 7 : i < 403 ? 5 : i % 3 ? 0xff : 1);
    size_t n = pcl_rle_inverted(in, sizeof in, enc);
    CHECK(n <= pcl_rle_bound(sizeof in));
    CHECK_EQ(enc[n - 1], 128);
    REQUIRE(rle_decode(enc, n, dec, sizeof dec) == sizeof in);
    int same = 1;
    for (int i = 0; i < 1000; i++) same &= dec[i] == (uint8_t)~in[i];
    CHECK(same);
    uint8_t zeros[1000] = {0};
    CHECK(pcl_rle_inverted(zeros, sizeof zeros, enc) <= 2 * (1000 / 128 + 1) + 1);
}

static char *find(char *hay, size_t n, const char *needle)
{
    size_t l = strlen(needle);
    for (size_t i = 0; i + l <= n; i++) if (!memcmp(hay + i, needle, l)) return hay + i;
    return NULL;
}

TEST(pdf_structure)
{
    buf b = {0};
    cmd(&b, "E");
    cmd(&b, "*t300R");
    cmd(&b, "*p16x0Y");
    cmd(&b, "*r1A");
    uint8_t r[] = {0xa5};
    row(&b, r, 1);
    txt(&b, "\f");
    cmd(&b, "&l26A");
    cmd(&b, "&l1O");
    cmd(&b, "*c8a1b0P");
    struct pcl_doc d;
    REQUIRE(render(&b, 2, &d) == 0);
    REQUIRE(d.npages == 2);
    for (int force = 0; force < 2; force++) {
        char *pdf = NULL;
        size_t n = 0;
        FILE *f = open_memstream(&pdf, &n);
        REQUIRE(f && pcl_write_pdf(&d, force ? "legal" : NULL, f) == 0);
        fclose(f);
        CHECK(n > 15 && !memcmp(pdf, "%PDF-1.4\n", 9));
        /* the cross-reference table: 8 objects, each where it says */
        char *sx = find(pdf, n, "startxref\n");
        REQUIRE(sx);
        long xref = atol(sx + 10);
        REQUIRE(xref > 0 && (size_t)xref < n && !memcmp(pdf + xref, "xref\n0 9\n", 9));
        char *e = pdf + xref + 9 + 20;
        for (int k = 1; k <= 8; k++, e += 20) {
            char want[32];
            snprintf(want, sizeof want, "%d 0 obj\n", k);
            long off = atol(e);
            CHECK(off > 0 && (size_t)off < n && !memcmp(pdf + off, want, strlen(want)));
        }
        CHECK(find(pdf, n, "trailer\n<< /Size 9 /Root 8 0 R >>"));
        CHECK(find(pdf, n, "7 0 obj\n<< /Type /Pages /Kids [5 0 R 6 0 R] /Count 2 >>"));
        CHECK(find(pdf, n, "8 0 obj\n<< /Type /Catalog /Pages 7 0 R >>"));
        if (!force) {
            CHECK(find(pdf, n, "/MediaBox [0 0 612.00 792.00]"));
            CHECK(find(pdf, n, "/MediaBox [0 0 841.68 595.20]"));     /* A4 landscape */
        } else {
            CHECK(find(pdf, n, "/MediaBox [0 0 612.00 1008.00]"));
            CHECK(find(pdf, n, "/MediaBox [0 0 1008.00 612.00]"));
        }
        /* the first page's image decodes to its bits, inverted (1 = white) */
        char *im = find(pdf, n, "1 0 obj\n<< /Type /XObject /Subtype /Image /Width 2550 /Height 3300 /ColorSpace /DeviceGray "
                                "/BitsPerComponent 1 /Filter /RunLengthDecode /Length ");
        REQUIRE(im);
        long len = atol(strstr(im, "/Length ") + 8);
        char *s = strstr(im, "stream\n") + 7;
        size_t sz = (size_t)d.pages[0].stride * d.pages[0].h;
        uint8_t *dec = malloc(sz);
        REQUIRE(rle_decode((uint8_t *)s, (size_t)len, dec, sz) == sz);
        CHECK(!memcmp(s + len, "\nendstream\nendobj\n", 18));
        CHECK_EQ(dec[2], (uint8_t)~0xa5);
        CHECK_EQ(dec[0], 0xff);
        free(dec);
        free(pdf);
    }
    pcl_free(&d);
    free(b.p);
}

/* ------------------------------------------------------------------ fonts */
/* a .pfb as on the CD: a vendor header, then the PFB segments (text, binary, end) */
static buf pfb(const char *name)
{
    buf b = {0};
    put(&b, "VENDOR\x80\x01 junk", 13);
    char t[256];
    int tl = snprintf(t, sizeof t, "%%!PS-AdobeFont-1.0: %s\r\n/FontName /%s def\r\ncurrentfile eexec\r", name, name);
    uint8_t h[6] = {0x80, 1, (uint8_t)tl, 0, 0, 0};
    put(&b, h, 6);
    put(&b, t, (size_t)tl);
    uint8_t bin[40];
    for (int i = 0; i < 40; i++) bin[i] = (uint8_t)(i * 13);
    uint8_t h2[6] = {0x80, 2, 40, 0, 0, 0};
    put(&b, h2, 6);
    put(&b, bin, 40);
    put(&b, "\x80\x03", 2);
    return b;
}

TEST(pfb_to_pfa)
{
    buf f = pfb("XeroxModern-000");
    char name[64];
    CHECK(psfont_name(f.p, f.n, name, sizeof name) == 0);
    CHECK_STREQ(name, "XeroxModern-000");
    size_t n;
    uint8_t *a = psfont_pfa(f.p, f.n, &n);
    REQUIRE(a);
    const char *want = "%!PS-AdobeFont-1.0: XeroxModern-000\n/FontName /XeroxModern-000 def\ncurrentfile eexec\n"
                       "000d1a2734414e5b6875828f9ca9b6c3d0ddeaf704111e2b3845525f6c798693\n"
                       "a0adbac7d4e1eefb\n";
    CHECK(n == strlen(want) && !memcmp(a, want, n));
    free(a);
    uint8_t text[] = "junk%!PS-AdobeFont-1.0\n/FontName /T def\n";
    a = psfont_pfa(text, sizeof text - 1, &n);
    CHECK(a && n == sizeof text - 5 && !memcmp(a, "%!PS", 4));
    free(a);
    free(f.p);
}

static int lookups;
static int lookup(void *ctx, const char *name, uint8_t **pfa, size_t *len)
{
    lookups++;
    if (strncmp(name, "Xerox", 5)) return -1;
    char t[128];
    int n = snprintf(t, sizeof t, "%%!FONT %s\n\n", name);
    *pfa = malloc((size_t)n);
    memcpy(*pfa, t, (size_t)n);
    *len = (size_t)n;
    return 0;
}

TEST(embed_fonts)
{
    const char *head = "%!PS-Adobe-3.0\n%%DocumentFonts: XeroxClassic-000 Courier\n%%+ XeroxModern-Bold-041\n"
                       "%%EndComments\n";
    const char *body = "/XeroxTitan-000 findfont 10 scalefont setfont\n"
                       "/XeroxBook-000 ff /Helvetica selectfont /XeroxClassic-000 findfont\n"
                       "/FontName /XeroxOwn-000 def /XeroxOwn-000 findfont\n";
    char ps[1024];
    snprintf(ps, sizeof ps, "%s%s", head, body);
    char used[256];
    size_t n, hl = strlen(head), bl = strlen(body);
    uint8_t *out = psfont_embed((const uint8_t *)ps, strlen(ps), lookup, NULL, &n, used, sizeof used);
    REQUIRE(out);
    CHECK_STREQ(used, "XeroxClassic-000, XeroxModern-Bold-041, XeroxTitan-000, XeroxBook-000");
    const char *res = "%%BeginResource: font XeroxClassic-000\n%!FONT XeroxClassic-000\n%%EndResource\n"
                      "%%BeginResource: font XeroxModern-Bold-041\n%!FONT XeroxModern-Bold-041\n%%EndResource\n"
                      "%%BeginResource: font XeroxTitan-000\n%!FONT XeroxTitan-000\n%%EndResource\n"
                      "%%BeginResource: font XeroxBook-000\n%!FONT XeroxBook-000\n%%EndResource\n";
    CHECK(n == hl + strlen(res) + bl);
    CHECK(!memcmp(out, head, hl) && !memcmp(out + hl, res, strlen(res)) && !memcmp(out + n - bl, body, bl));
    free(out);
    /* no header comments: after the first line; no fonts: unchanged */
    const char *ps2 = "%!\n/XeroxA-1 findfont\n";
    out = psfont_embed((const uint8_t *)ps2, strlen(ps2), lookup, NULL, &n, used, sizeof used);
    const char *want2 = "%!\n%%BeginResource: font XeroxA-1\n%!FONT XeroxA-1\n%%EndResource\n/XeroxA-1 findfont\n";
    CHECK(out && n == strlen(want2) && !memcmp(out, want2, n));
    free(out);
    const char *ps3 = "%!\n/Times-Roman findfont\n";
    out = psfont_embed((const uint8_t *)ps3, strlen(ps3), lookup, NULL, &n, used, sizeof used);
    CHECK(out && n == strlen(ps3) && !memcmp(out, ps3, n) && !*used);
    free(out);
}

/* ------------------------------------------------------------------ the program */
static int run_bin(char *const argv[], const char *in, const char *outfile, char *const env[])
{
    pid_t p = fork();
    if (p == 0) {
        FILE *f = fopen(outfile, "w");
        if (f) { dup2(fileno(f), 1); dup2(fileno(f), 2); }
        if (in) { FILE *i = fopen(in, "r"); if (i) dup2(fileno(i), 0); }
        for (int k = 0; env && env[k]; k++) putenv(env[k]);
        execv(argv[0], argv);
        _exit(127);
    }
    int st;
    waitpid(p, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static char *slurp(const char *p, size_t *n)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    char *b = malloc(1 << 20);
    *n = fread(b, 1, (1 << 20) - 1, f);
    b[*n] = 0;
    fclose(f);
    return b;
}

TEST(render_command)
{
    buf b = {0};
    cmd(&b, "E");
    cmd(&b, "&l26A");
    cmd(&b, "*c10a10b0P");
    char in[300], out[300], log[300];
    snprintf(in, sizeof in, "%s/job.pcl", TMP);
    snprintf(out, sizeof out, "%s/job.pdf", TMP);
    snprintf(log, sizeof log, "%s/render.log", TMP);
    FILE *f = fopen(in, "wb");
    fwrite(b.p, 1, b.n, f);
    fclose(f);
    char *argv[] = {GVXPRINTD_BIN, "render", in, out, NULL};
    CHECK_EQ(run_bin(argv, NULL, log, NULL), 0);
    size_t n;
    char *got = slurp(log, &n), want[400];
    snprintf(want, sizeof want, "%s: 1 page(s), paper a4\n", out);
    CHECK_STREQ(got, want);
    free(got);
    got = slurp(out, &n);
    CHECK(got && n > 100 && !memcmp(got, "%PDF-1.4", 8) && find(got, n, "/MediaBox [0 0 595.20 841.68]"));
    free(got);
    char *bad[] = {GVXPRINTD_BIN, "render", in, out, "--paper", "folio", NULL};
    CHECK(run_bin(bad, NULL, log, NULL) != 0);
    free(b.p);
}

/* lp: a job for GlobalView_PDF goes to the daemon's drop directory (text: as it is) */
TEST(lp_command)
{
    char drop[300], in[300], log[300], env1[400];
    snprintf(drop, sizeof drop, "%s/jobs", TMP);
    mkdir(drop, 0700);
    snprintf(in, sizeof in, "%s/job.txt", TMP);
    snprintf(log, sizeof log, "%s/lp.log", TMP);
    FILE *f = fopen(in, "w");
    fputs("\x04hello\r\n\x04", f);
    fclose(f);
    snprintf(env1, sizeof env1, "GVX_PRINT_DROP=%s", drop);
    char *env[] = {env1, "GVX_HOME=", "GVX_SESSION=", "LPDEST=", NULL};
    char *argv[] = {GVXPRINTD_BIN, "lp", "-c", "-dGlobalView_PDF", "-n", "1", NULL};
    CHECK_EQ(run_bin(argv, in, log, env), 0);
    size_t n;
    char *got = slurp(log, &n);
    CHECK(got && strstr(got, "request id is GlobalView_PDF-") && strstr(got, " (1 file(s))\n"));
    free(got);
    char cmdl[700], list[300];
    snprintf(list, sizeof list, "%s/list", TMP);
    snprintf(cmdl, sizeof cmdl, "ls '%s' > '%s'", drop, list);
    CHECK(system(cmdl) == 0);
    got = slurp(list, &n);
    CHECK(got && !strncmp(got, "GlobalView_PDF-", 15) && strstr(got, ".txt\n") && !strstr(got, ".part"));
    if (got) {
        char p[700];
        got[strcspn(got, "\n")] = 0;
        snprintf(p, sizeof p, "%s/%s", drop, got);
        char *job = slurp(p, &n);
        CHECK(job && n == 5 && !memcmp(job, "hello", 5));
        free(job);
    }
    free(got);
}

int main(void)
{
    snprintf(TMP, sizeof TMP, "/tmp/gvxprintd-test-XXXXXX");
    const char *td = getenv("TMPDIR");
    if (td && *td) snprintf(TMP, sizeof TMP, "%s/gvxprintd-test-XXXXXX", td);
    if (!mkdtemp(TMP)) { perror("mkdtemp"); return 2; }
    RUN(empty_job_is_one_blank_page);
    RUN(raster_uncompressed);
    RUN(raster_scaled);
    RUN(raster_compression);
    RUN(soft_font_text);
    RUN(rectangles);
    RUN(pages_and_paper);
    RUN(robust);
    RUN(rle);
    RUN(pdf_structure);
    RUN(pfb_to_pfa);
    RUN(embed_fonts);
    RUN(render_command);
    RUN(lp_command);
    char c[300];
    snprintf(c, sizeof c, "rm -rf '%s'", TMP);
    if (system(c)) {}
    return harness_done();
}
