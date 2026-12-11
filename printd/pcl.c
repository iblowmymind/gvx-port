/*
 * pcl.c - PCL 5 to 1-bit pages, and pages to PDF (see pcl.h).
 *
 * Coordinates are in 1/300 inch (the PCL unit); the cursor and the raster position are
 * kept in 64 bits and clamped, so nonsense in a job cannot overflow them.
 */
#include "pcl.h"
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

static const struct { int code, w, h; const char *name; } PAPER[] = {
    {1, 2175, 3150, "executive"}, {2, 2550, 3300, "letter"}, {3, 2550, 4200, "legal"},
    {6, 3300, 5100, "ledger"}, {26, 2480, 3507, "a4"}, {27, 3507, 4960, "a3"},
    {25, 1748, 2480, "a5"}, {45, 2149, 3035, "b5"}, {80, 1162, 2250, "monarch"},
    {81, 1237, 2850, "com10"}, {90, 1299, 2598, "dl"}, {91, 1913, 2704, "c5"},
};
#define NPAPER (int)(sizeof PAPER / sizeof *PAPER)

static int paper_index(long code)
{
    for (int i = 0; i < NPAPER; i++) if (PAPER[i].code == code) return i;
    return 1;   /* letter */
}
int pcl_paper_code(const char *name)
{
    for (int i = 0; name && i < NPAPER; i++) if (!strcmp(PAPER[i].name, name)) return PAPER[i].code;
    return -1;
}
const char *pcl_paper_name(int code) { return PAPER[paper_index(code)].name; }
void pcl_paper_size(int code, int *w, int *h) { int i = paper_index(code); *w = PAPER[i].w; *h = PAPER[i].h; }

/* ------------------------------------------------------------------ the interpreter */
#define LIM 1000000000000000LL      /* coordinates and parameters are clamped to +-1e15 */
typedef long long ll;

static ll clampd(double v) { return v != v ? 0 : v > LIM ? LIM : v < -LIM ? -LIM : (ll)v; }
static ll clampl(ll v) { return v > LIM ? LIM : v < -LIM ? -LIM : v; }
static ll floordiv(ll a, ll b) { ll q = a / b; return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q; }

struct glyph { ll left, top, w, h, dx; uint8_t *rows; size_t nrows; };
struct font { ll id; struct glyph *ch[256]; };

struct pcl {
    struct pcl_doc *doc;
    ll paper, orient;
    struct pcl_page *page;      /* the page being drawn, or NULL */
    ll res, x, y;
    int raster_on;
    ll raster_left, raster_y, raster_width;
    int has_raster_width;
    ll compress;
    uint8_t *seed; size_t nseed, capseed;
    uint8_t *row; size_t caprow;    /* decode buffer */
    struct font *fonts; int nfonts;
    ll font_id, char_code;
    ll primary, secondary;
    int has_primary, has_secondary, shift;
    ll hmi, vmi, rect_w, rect_h, top_margin, pattern_id;
    int oom;
};

static void dims(const struct pcl *p, int *w, int *h)
{
    int i = paper_index(p->paper);
    if (p->orient & 1) { *w = PAPER[i].h; *h = PAPER[i].w; }
    else { *w = PAPER[i].w; *h = PAPER[i].h; }
}

static struct pcl_page *cur(struct pcl *p)
{
    if (!p->page) {
        struct pcl_page *g = calloc(1, sizeof *g);
        if (!g) { p->oom = 1; return NULL; }
        dims(p, &g->w, &g->h);
        g->stride = (g->w + 7) / 8;
        g->bits = calloc((size_t)g->stride * g->h, 1);
        if (!g->bits) { free(g); p->oom = 1; return NULL; }
        p->page = g;
    }
    return p->page;
}

static void eject(struct pcl *p, int force)
{
    if (p->page && (p->page->marked || force)) {
        struct pcl_doc *d = p->doc;
        if (d->npages == d->cap) {
            int nc = d->cap ? d->cap * 2 : 8;
            struct pcl_page *np = realloc(d->pages, nc * sizeof *np);
            if (!np) { p->oom = 1; free(p->page->bits); free(p->page); p->page = NULL; return; }
            d->pages = np; d->cap = nc;
        }
        p->page->paper = (int)clampl(p->paper);
        p->page->orient = (int)clampl(p->orient);
        d->pages[d->npages++] = *p->page;
        free(p->page);
    } else if (p->page) {
        free(p->page->bits);
        free(p->page);
    }
    p->page = NULL;
    p->x = 0;
    p->y = p->top_margin;
}

/* OR a 1-bit row (most significant bit first) at x, y; scale > 1 replicates pixels */
static void put_row(struct pcl_page *g, ll x, ll y, const uint8_t *row, size_t len, ll nbits, ll scale)
{
    if (!g || y < 0 || y >= g->h) return;
    uint8_t *base = g->bits + (size_t)y * g->stride;
    if (scale == 1 && x >= 0 && x % 8 == 0) {
        ll n = (ll)len, room = g->stride - x / 8, nb = floordiv(nbits + 7, 8);
        if (room < n) n = room;
        if (nb < n) n = nb;
        for (ll i = 0; i < n; i++)
            if (row[i]) { base[x / 8 + i] |= row[i]; g->marked = 1; }
        return;
    }
    for (ll i = 0; i < nbits; i++) {
        if (!(row[i >> 3] & (0x80 >> (i & 7)))) continue;
        for (ll k = 0; k < scale; k++) {
            ll px = x + i * scale + k;
            if (px >= 0 && px < g->w) { base[px >> 3] |= 0x80 >> (px & 7); g->marked = 1; }
        }
    }
}

static void fill(struct pcl_page *g, ll x, ll y, ll w, ll h, ll step)
{
    if (!g) return;
    ll x0 = x > 0 ? x : 0, y0 = y > 0 ? y : 0;
    ll x1 = x + w < g->w ? x + w : g->w, y1 = y + h < g->h ? y + h : g->h;
    for (ll yy = y0; yy < y1; yy++) {
        uint8_t *base = g->bits + (size_t)yy * g->stride;
        for (ll xx = x0; xx < x1; xx++)
            if (!step || (xx % step == 0 && yy % step == 0)) base[xx >> 3] |= 0x80 >> (xx & 7);
    }
    if (x1 > x0 && y1 > y0) g->marked = 1;
}

/* the decode buffer holds at least N bytes */
static int row_room(struct pcl *p, size_t n)
{
    if (n <= p->caprow) return 0;
    size_t c = p->caprow ? p->caprow : 256;
    while (c < n) c *= 2;
    uint8_t *r = realloc(p->row, c);
    if (!r) { p->oom = 1; return -1; }
    p->row = r; p->caprow = c;
    return 0;
}

/* one raster row, decompressed with the current method; the result is the next seed */
static size_t decode_row(struct pcl *p, const uint8_t *d, size_t n)
{
    size_t o = 0, i = 0;
    ll m = p->compress;
#define NEED(k) do { if (row_room(p, (k)) < 0) return 0; } while (0)
    if (m == 1) {                       /* run length: count, byte */
        for (i = 0; i + 1 < n; i += 2) {
            NEED(o + d[i] + 1);
            memset(p->row + o, d[i + 1], (size_t)d[i] + 1);
            o += (size_t)d[i] + 1;
        }
    } else if (m == 2) {                /* TIFF packbits */
        while (i < n) {
            uint8_t c = d[i++];
            if (c < 128) {
                size_t k = (size_t)c + 1;
                if (k > n - i) k = n - i;
                NEED(o + k);
                memcpy(p->row + o, d + i, k);
                o += k;
                i += (size_t)c + 1;
                if (i > n) i = n;
            } else if (c > 128) {
                if (i < n) { NEED(o + 257 - c); memset(p->row + o, d[i], 257 - (size_t)c); o += 257 - (size_t)c; }
                i++;
            }
        }
    } else if (m == 3 || m == 9) {      /* delta row (9: with run-length replacement) */
        NEED(p->nseed + 1);
        memcpy(p->row, p->seed, p->nseed);
        o = p->nseed;
        size_t pos = 0;
        while (i < n) {
            uint8_t cmd = d[i++];
            size_t off, cnt;
            if (m == 3) {
                cnt = (size_t)(cmd >> 5) + 1;
                off = cmd & 31;
                if (off == 31)
                    while (i < n) { off += d[i++]; if (d[i - 1] != 255) break; }
                pos += off;
                size_t rl = cnt < n - i ? cnt : n - i;  /* (short at the end of the data) */
                NEED(pos + cnt + o);
                if (o < pos + cnt) { memset(p->row + o, 0, pos + cnt - o); o = pos + cnt; }
                /* rows[pos:pos+cnt] = rep: a short rep closes the gap */
                memcpy(p->row + pos, d + i, rl);
                if (rl < cnt) { memmove(p->row + pos + rl, p->row + pos + cnt, o - pos - cnt); o -= cnt - rl; }
                i += cnt;
                if (i > n) i = n;
                pos += cnt;
            } else {
                int comp = cmd >> 7, ext_off, ext_cnt;
                if (!comp) { off = (cmd >> 3) & 15; cnt = (size_t)(cmd & 7) + 1; ext_off = off == 15; ext_cnt = cnt == 8; }
                else { off = (cmd >> 5) & 3; cnt = (size_t)(cmd & 31) + 2; ext_off = off == 3; ext_cnt = cnt == 33; }
                if (ext_off) while (i < n) { off += d[i++]; if (d[i - 1] != 255) break; }
                if (ext_cnt) while (i < n) { cnt += d[i++]; if (d[i - 1] != 255) break; }
                pos += off;
                size_t rl;
                const uint8_t *src = NULL;
                int rep = 0;
                if (!comp) { rl = cnt < n - i ? cnt : n - i; src = d + i; i += cnt; if (i > n) i = n; }
                else { rl = i < n ? cnt : 0; rep = i < n ? d[i] : 0; i++; }
                NEED(pos + rl + 1);
                if (o < pos + rl) { memset(p->row + o, 0, pos + rl - o); o = pos + rl; }
                if (src) memcpy(p->row + pos, src, rl);
                else memset(p->row + pos, rep, rl);
                pos += rl;
            }
        }
    } else {
        NEED(n + 1);
        memcpy(p->row, d, n);
        o = n;
    }
#undef NEED
    if (o > p->capseed) {
        uint8_t *s = realloc(p->seed, o);
        if (!s) { p->oom = 1; return 0; }
        p->seed = s; p->capseed = o;
    }
    memcpy(p->seed, p->row, o);
    p->nseed = o;
    return o;
}

static void raster_row(struct pcl *p, const uint8_t *data, size_t n)
{
    ll scale = p->res ? 300 / p->res : 0;
    if (scale < 1) scale = 1;
    size_t len = decode_row(p, data, n);
    if (p->oom) return;
    ll nbits = (ll)len * 8;
    if (p->has_raster_width && p->raster_width < nbits) nbits = p->raster_width;
    struct pcl_page *g = cur(p);
    for (ll k = 0; k < scale; k++) put_row(g, p->raster_left, p->raster_y + k, p->row, len, nbits, scale);
    p->raster_y = clampl(p->raster_y + scale);
    p->y = p->raster_y;
}

static struct font *font(struct pcl *p, ll id, int make)
{
    for (int i = 0; i < p->nfonts; i++) if (p->fonts[i].id == id) return &p->fonts[i];
    if (!make) return NULL;
    struct font *f = realloc(p->fonts, (p->nfonts + 1) * sizeof *f);
    if (!f) { p->oom = 1; return NULL; }
    p->fonts = f;
    memset(&f[p->nfonts], 0, sizeof *f);
    f[p->nfonts].id = id;
    return &f[p->nfonts++];
}

static int be16(const uint8_t *b) { return b[0] << 8 | b[1]; }
static int sbe16(const uint8_t *b) { return (int16_t)(uint16_t)(b[0] << 8 | b[1]); }

static void char_download(struct pcl *p, const uint8_t *d, size_t n)
{
    if (n < 16 || d[0] != 4 || d[1] != 0) return;      /* bitmap characters only, no continuation */
    if (p->char_code < 0 || p->char_code > 255) return; /* (no text byte can print it) */
    struct font *f = font(p, p->font_id, 1);
    if (!f) return;
    struct glyph *g = calloc(1, sizeof *g);
    if (!g || !(g->rows = malloc(n - 16 + 1))) { free(g); p->oom = 1; return; }
    g->left = sbe16(d + 6); g->top = sbe16(d + 8); g->w = be16(d + 10); g->h = be16(d + 12);
    g->dx = sbe16(d + 14);
    memcpy(g->rows, d + 16, n - 16);
    g->nrows = n - 16;
    struct glyph **slot = &f->ch[p->char_code];
    if (*slot) { free((*slot)->rows); free(*slot); }
    *slot = g;
}

static void text(struct pcl *p, int code)
{
    struct font *f = NULL;
    if (p->shift && p->has_secondary) f = font(p, p->secondary, 0);
    else if (p->has_primary) f = font(p, p->primary, 0);
    struct glyph *c = f ? f->ch[code] : NULL;
    if (!c) { p->x = clampl(p->x + p->hmi); return; }
    size_t stride = (size_t)(c->w + 7) / 8;
    struct pcl_page *g = cur(p);
    for (ll r = 0; r < c->h; r++) {
        if ((size_t)(r + 1) * stride > c->nrows) break;
        put_row(g, p->x + c->left, p->y - c->top + r, c->rows + r * stride, stride, c->w, 1);
    }
    p->x = clampl(p->x + (c->dx ? floordiv(c->dx, 4) : p->hmi));     /* delta x is in quarter dots */
}

/* the parameter's value: v as a number, iv as an integer (0 without digits) */
static double num(const char *v, int *ok)
{
    char *e;
    double r = strtod(v, &e);
    *ok = e != v && !*e;
    return *ok ? r : 0;
}

static void param(struct pcl *p, char pc, char gc, const char *v, char term, const uint8_t *data, size_t ndata)
{
    int ok;
    double fv = num(v, &ok);
    ll iv = clampd(fv);
    int rel = v[0] == '+' || v[0] == '-';
    char t = term >= 'A' && term <= 'Z' ? term + 32 : term;
#define K(a, b, c) (pc == a && gc == b && t == c)
    if (K('&', 'l', 'a')) { eject(p, 0); p->paper = iv; }
    else if (K('&', 'l', 'o')) { eject(p, 0); p->orient = iv; }
    else if (K('&', 'l', 'h')) { if (iv == 0) eject(p, 0); }          /* paper source; 0 ejects */
    else if (K('&', 'a', 'g')) { if (iv) eject(p, 0); }               /* duplex side: a new page */
    else if (K('&', 'l', 'e')) p->top_margin = clampl(iv * p->vmi);   /* top margin in lines */
    else if (K('*', 't', 'r')) p->res = iv ? iv : 75;
    else if (K('*', 'p', 'x')) p->x = rel ? clampl(p->x + iv) : iv;
    else if (K('*', 'p', 'y')) p->y = rel ? clampl(p->y + iv) : iv;
    else if (K('&', 'a', 'h')) { ll d = clampd(fv * 300 / 720); p->x = rel ? clampl(p->x + d) : d; }  /* decipoints */
    else if (K('&', 'a', 'v')) { ll d = clampd(fv * 300 / 720); p->y = rel ? clampl(p->y + d) : d; }
    else if (K('&', 'a', 'c')) p->x = clampl((rel ? p->x : 0) + clampd(fv * (double)p->hmi));        /* columns */
    else if (K('&', 'a', 'r')) p->y = clampl((rel ? p->y : p->top_margin) + clampd(fv * (double)p->vmi)); /* rows */
    else if (K('&', 'k', 'h')) p->hmi = clampd(fv * 300 / 120);       /* HMI in 1/120 inch */
    else if (K('&', 'l', 'c')) p->vmi = clampd(fv * 300 / 48);        /* VMI in 1/48 inch */
    else if (K('&', 'l', 'd')) { if (iv) p->vmi = floordiv(300, iv); }
    else if (K('*', 'r', 'a')) {
        p->raster_on = 1;
        p->raster_left = iv == 1 ? p->x : 0;
        p->raster_y = p->y;
        p->nseed = 0;
    } else if (K('*', 'r', 'b') || K('*', 'r', 'c')) {
        p->raster_on = 0;
        p->nseed = 0;
        if (t == 'c') p->compress = 0;
    } else if (K('*', 'r', 's')) { p->raster_width = iv; p->has_raster_width = 1; }
    else if (K('*', 'b', 'm')) p->compress = iv;
    else if (K('*', 'b', 'w') || K('*', 'b', 'v')) {
        if (!p->raster_on) { p->raster_on = 1; p->raster_left = 0; p->raster_y = p->y; }
        raster_row(p, data, ndata);
    } else if (K('*', 'b', 'y')) {
        ll scale = p->res ? 300 / p->res : 0;
        if (scale < 1) scale = 1;
        p->raster_y = clampl(p->raster_y + clampl(iv * scale));
        p->y = p->raster_y;
        p->nseed = 0;
    } else if (K('*', 'c', 'a')) p->rect_w = iv;
    else if (K('*', 'c', 'b')) p->rect_h = iv;
    else if (K('*', 'c', 'h')) p->rect_w = clampd(fv * 300 / 720);
    else if (K('*', 'c', 'v')) p->rect_h = clampd(fv * 300 / 720);
    else if (K('*', 'c', 'g')) p->pattern_id = iv;
    else if (K('*', 'c', 'p')) {
        /* 0 black, 2 shaded (pattern id: percent; a grid as dense as the shade), 3 pattern
           (drawn black) */
        if ((iv == 0 || iv == 2 || iv == 3) && !(iv == 2 && p->pattern_id == 0)) {
            ll step = 0;
            if (iv == 2 && p->pattern_id < 100) {
                ll g = p->pattern_id < 1 ? 1 : p->pattern_id > 100 ? 100 : p->pattern_id;
                step = (ll)nearbyint(sqrt(100.0 / (double)g));
                if (step < 1) step = 1;
            }
            fill(cur(p), p->x, p->y, p->rect_w, p->rect_h, step);
        }
    } else if (K('*', 'c', 'd')) p->font_id = iv;
    else if (K('*', 'c', 'e')) p->char_code = iv;
    else if (K('(', 0, 'x')) { p->primary = iv; p->has_primary = 1; }
    else if (K(')', 0, 'x')) { p->secondary = iv; p->has_secondary = 1; }
#undef K
}

int pcl_render(const uint8_t *d, size_t n, int paper, struct pcl_doc *doc)
{
    struct pcl P, *p = &P;
    memset(p, 0, sizeof *p);
    p->doc = doc;
    p->paper = paper;
    p->res = 75;                    /* raster resolution */
    p->hmi = 30;                    /* 10 cpi */
    p->vmi = 50;                    /* 6 lpi */
    p->top_margin = 150;            /* 1/2 inch */
    p->y = p->top_margin;
    int before = doc->npages;
    size_t i = 0;
    while (i < n && !p->oom) {
        uint8_t c = d[i];
        if (c == 0x1b && i + 1 < n) {
            uint8_t c1 = d[i + 1];
            if (c1 == 'E') {
                eject(p, 0);
                i += 2;
                p->x = 0; p->y = p->top_margin; p->compress = 0; p->res = 75;
                continue;
            }
            if (c1 >= 0x21 && c1 <= 0x2f) {     /* a parameterised command */
                char pc = (char)c1, gc = 0;
                size_t j = i + 2;
                if (j < n && d[j] >= 0x60 && d[j] <= 0x7e) gc = (char)d[j++];
                while (j < n) {
                    char v[40];
                    size_t k = 0, lim = n - j < 32 ? n - j : 32;
                    if (k < lim && (d[j] == '+' || d[j] == '-')) k++;
                    while (k < lim && d[j + k] >= '0' && d[j + k] <= '9') k++;
                    if (k < lim && d[j + k] == '.') { k++; while (k < lim && d[j + k] >= '0' && d[j + k] <= '9') k++; }
                    memcpy(v, d + j, k);
                    v[k] = 0;
                    j += k;
                    if (j >= n) break;
                    char t = (char)d[j++];
                    char T = t >= 'a' && t <= 'z' ? t - 32 : t;
                    const uint8_t *data = d + j;
                    size_t ndata = 0;
                    if (T == 'W' || (pc == '*' && gc == 'b' && T == 'V')) {
                        int ok;
                        ll cnt = clampd(num(v, &ok));
                        if (cnt < 0) cnt = 0;
                        ndata = (size_t)cnt < n - j ? (size_t)cnt : n - j;
                        j = (size_t)cnt < n - j ? j + (size_t)cnt : n;
                    }
                    if (pc == '(' && gc == 's' && T == 'W') char_download(p, data, ndata);
                    else if (pc == ')' && gc == 's' && T == 'W') { if (!p->has_primary) { p->primary = p->font_id; p->has_primary = 1; } }
                    else param(p, pc, gc, v, t, data, ndata);
                    if (!(t >= 'a' && t <= 'z')) break;
                }
                i = j;
                continue;
            }
            i += 2;
            continue;
        }
        switch (c) {
        case 0x0c: eject(p, 1); break;
        case 0x0d: p->x = 0; break;
        case 0x0a: p->y = clampl(p->y + p->vmi); break;
        case 0x08: p->x = p->x - p->hmi > 0 ? p->x - p->hmi : 0; break;
        case 0x09: { ll tab = p->hmi * 8; if (tab > 0) p->x = clampl((floordiv(p->x, tab) + 1) * tab); break; }
        case 0x0e: p->shift = 1; break;
        case 0x0f: p->shift = 0; break;
        default: if (c >= 0x20) text(p, c);
        }
        i++;
    }
    if (!p->oom) eject(p, 0);
    if (!p->oom && doc->npages == before) {     /* nothing marked: one blank page */
        cur(p);
        if (p->page) eject(p, 1);
    }
    if (p->page) { free(p->page->bits); free(p->page); }
    for (int k = 0; k < p->nfonts; k++)
        for (int c = 0; c < 256; c++) if (p->fonts[k].ch[c]) { free(p->fonts[k].ch[c]->rows); free(p->fonts[k].ch[c]); }
    free(p->fonts);
    free(p->seed);
    free(p->row);
    return p->oom ? -1 : 0;
}

void pcl_free(struct pcl_doc *doc)
{
    for (int i = 0; i < doc->npages; i++) free(doc->pages[i].bits);
    free(doc->pages);
    memset(doc, 0, sizeof *doc);
}

/* ------------------------------------------------------------------ PDF */
size_t pcl_rle_bound(size_t n) { return n + n / 128 + 2; }

size_t pcl_rle_inverted(const uint8_t *in, size_t n, uint8_t *out)
{
    size_t i = 0, o = 0;
    while (i < n) {
        size_t r = 1;
        while (i + r < n && r < 128 && in[i + r] == in[i]) r++;
        if (r >= 2) {                           /* a run: 257 - length, byte */
            out[o++] = (uint8_t)(257 - r);
            out[o++] = (uint8_t)~in[i];
            i += r;
            continue;
        }
        size_t s = i, l = 0;                    /* literal bytes up to the next run */
        while (i < n && l < 128 && !(i + 1 < n && in[i + 1] == in[i])) { i++; l++; }
        if (!l) { i++; l = 1; }
        out[o++] = (uint8_t)(l - 1);
        for (size_t k = 0; k < l; k++) out[o++] = (uint8_t)~in[s + k];
    }
    out[o++] = 128;                             /* EOD */
    return o;
}

struct pdfw { FILE *f; long off; int err; };
static void wr(struct pdfw *w, const void *b, size_t n)
{
    if (n && fwrite(b, 1, n, w->f) != n) w->err = 1;
    w->off += (long)n;
}
static void wf(struct pdfw *w, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void wf(struct pdfw *w, const char *fmt, ...)
{
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sizeof b) { w->err = 1; return; }
    wr(w, b, (size_t)n);
}

int pcl_write_pdf(const struct pcl_doc *doc, const char *force_paper, FILE *out)
{
    /* objects: per page an image and a content stream, then the pages, Pages, Catalog */
    int np = doc->npages, nobj = 3 * np + 2;
    int pages_obj = 2 * np + np + 1, cat = pages_obj + 1;
    long *offs = calloc((size_t)nobj + 1, sizeof *offs);
    double *pw = calloc((size_t)np + 1, sizeof *pw), *ph = calloc((size_t)np + 1, sizeof *ph);
    if (!offs || !pw || !ph) { free(offs); free(pw); free(ph); return -1; }
    struct pdfw W = {out, 0, 0}, *w = &W;
    wr(w, "%PDF-1.4\n%\xe2\xe3\xcf\xd3\n", 15);
    int k = 0;
    for (int i = 0; i < np && !w->err; i++) {
        const struct pcl_page *g = &doc->pages[i];
        size_t n = (size_t)g->stride * g->h;
        uint8_t *rle = malloc(pcl_rle_bound(n));
        if (!rle) { w->err = 1; break; }
        size_t len = pcl_rle_inverted(g->bits, n, rle);
        offs[++k] = w->off;
        wf(w, "%d 0 obj\n<< /Type /XObject /Subtype /Image /Width %d /Height %d /ColorSpace /DeviceGray "
              "/BitsPerComponent 1 /Filter /RunLengthDecode /Length %zu >>\nstream\n", k, g->w, g->h, len);
        wr(w, rle, len);
        wf(w, "\nendstream\nendobj\n");
        free(rle);
        pw[i] = g->w * 72.0 / 300; ph[i] = g->h * 72.0 / 300;
        int fc = force_paper ? pcl_paper_code(force_paper) : -1;
        if (fc >= 0) {
            int fw, fh;
            pcl_paper_size(fc, &fw, &fh);
            if (g->orient & 1) { int t = fw; fw = fh; fh = t; }
            pw[i] = fw * 72.0 / 300; ph[i] = fh * 72.0 / 300;
        }
        char content[128];
        int cl = snprintf(content, sizeof content, "q %.2f 0 0 %.2f 0 0 cm /Im0 Do Q", pw[i], ph[i]);
        offs[++k] = w->off;
        wf(w, "%d 0 obj\n<< /Length %d >>\nstream\n%s\nendstream\nendobj\n", k, cl, content);
    }
    for (int i = 0; i < np && !w->err; i++) {
        offs[++k] = w->off;
        wf(w, "%d 0 obj\n<< /Type /Page /Parent %d 0 R /MediaBox [0 0 %.2f %.2f] /Resources << /XObject << /Im0 %d 0 R >> >> "
              "/Contents %d 0 R >>\nendobj\n", k, pages_obj, pw[i], ph[i], 2 * i + 1, 2 * i + 2);
    }
    offs[++k] = w->off;
    wf(w, "%d 0 obj\n<< /Type /Pages /Kids [", k);
    for (int i = 0; i < np; i++) wf(w, i ? " %d 0 R" : "%d 0 R", 2 * np + 1 + i);
    wf(w, "] /Count %d >>\nendobj\n", np);
    offs[++k] = w->off;
    wf(w, "%d 0 obj\n<< /Type /Catalog /Pages %d 0 R >>\nendobj\n", k, pages_obj);
    long x = w->off;
    wf(w, "xref\n0 %d\n0000000000 65535 f \n", nobj + 1);
    for (int i = 1; i <= nobj; i++) wf(w, "%010ld 00000 n \n", offs[i]);
    wf(w, "trailer\n<< /Size %d /Root %d 0 R >>\nstartxref\n%ld\n%%%%EOF\n", nobj + 1, cat, x);
    free(offs); free(pw); free(ph);
    if (fflush(out) != 0) w->err = 1;
    return w->err ? -1 : 0;
}
