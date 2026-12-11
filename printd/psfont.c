/*
 * psfont.c - Type 1 fonts embedded in PostScript jobs (see psfont.h).
 */
#include "psfont.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int is_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
static int is_word(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
static int is_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int is_namec(int c) { return is_word(c) || c == '.' || c == '+' || c == '-'; }

static const uint8_t *find(const uint8_t *d, size_t n, size_t from, const char *s)
{
    size_t l = strlen(s);
    for (size_t i = from; i + l <= n; i++) if (!memcmp(d + i, s, l)) return d + i;
    return NULL;
}

/* "/FontName" whitespace "/" then the name (up to whitespace) */
static int fontname_at(const uint8_t *d, size_t n, size_t i, size_t *ns, size_t *nl)
{
    if (i + 9 > n || memcmp(d + i, "/FontName", 9)) return 0;
    size_t j = i + 9;
    while (j < n && is_space(d[j])) j++;
    if (j >= n || d[j] != '/') return 0;
    size_t s = ++j;
    while (j < n && !is_space(d[j])) j++;
    if (j == s) return 0;
    *ns = s; *nl = j - s;
    return 1;
}

int psfont_name(const uint8_t *d, size_t n, char *name, size_t namelen)
{
    size_t s, l;
    for (size_t i = 0; i < n; i++)
        if (d[i] == '/' && fontname_at(d, n, i, &s, &l)) {
            if (l >= namelen) return -1;
            memcpy(name, d + s, l);
            name[l] = 0;
            return 0;
        }
    return -1;
}

uint8_t *psfont_pfa(const uint8_t *d, size_t n, size_t *outn)
{
    /* the CD's .pfb files carry a font vendor's header before the PFB segments: the first
       segment is the one whose text starts with %! */
    const uint8_t *p = find(d, n, 0, "\x80\x01");
    while (p && !((size_t)(p - d) + 8 <= n && p[6] == '%' && p[7] == '!')) p = find(d, n, (size_t)(p - d) + 1, "\x80\x01");
    if (!p) {
        const uint8_t *j = find(d, n, 0, "%!");
        size_t off = j ? (size_t)(j - d) : 0;
        uint8_t *o = malloc(n - off + 1);
        if (!o) return NULL;
        memcpy(o, d + off, n - off);
        *outn = n - off;
        return o;
    }
    size_t cap = 3 * n + 64, o = 0, i = (size_t)(p - d);
    uint8_t *out = malloc(cap);
    if (!out) return NULL;
    static const char hx[] = "0123456789abcdef";
    while (i + 1 < n && d[i] == 0x80) {
        int t = d[i + 1];
        if (t == 3) break;
        uint32_t len = 0;
        for (int k = 0; k < 4 && i + 2 + k < n; k++) len |= (uint32_t)d[i + 2 + k] << (8 * k);
        size_t s = i + 6 < n ? i + 6 : n, e = s + len < n && s + len >= s ? s + len : n;
        i = i + 6 + (size_t)len;
        if (i < s) i = n;           /* (a length past the end) */
        if (t == 1) {
            for (size_t k = s; k < e; k++) {
                if (d[k] == '\r') { out[o++] = '\n'; if (k + 1 < e && d[k + 1] == '\n') k++; }
                else out[o++] = d[k];
            }
        } else {
            size_t col = 0;
            for (size_t k = s; k < e; k++) {
                if (col == 64) { out[o++] = '\n'; col = 0; }
                out[o++] = hx[d[k] >> 4]; out[o++] = hx[d[k] & 15];
                col += 2;
            }
            out[o++] = '\n';
        }
    }
    *outn = o;
    return out;
}

/* a font name the job uses, at d[i]: "/Name findfont|ff|selectfont", or the fonts of a
   %%DocumentFonts (...) comment; *end is where scanning goes on, names go to fn */
struct names { char (*v)[256]; int n, cap; };
static void add_name(struct names *w, const uint8_t *s, size_t l)
{
    if (!l || l >= 256) return;
    for (int i = 0; i < w->n; i++) if (strlen(w->v[i]) == l && !memcmp(w->v[i], s, l)) return;
    if (w->n == w->cap) {
        int nc = w->cap ? w->cap * 2 : 16;
        char (*nv)[256] = realloc(w->v, (size_t)nc * sizeof *nv);
        if (!nv) return;
        w->v = nv; w->cap = nc;
    }
    memcpy(w->v[w->n], s, l);
    w->v[w->n++][l] = 0;
}

static int keyword_at(const uint8_t *d, size_t n, size_t j, size_t *end)
{
    if (j + 8 <= n && !memcmp(d + j, "findfont", 8)) { *end = j + 8; return 1; }
    if (j + 2 <= n && !memcmp(d + j, "ff", 2) && (j + 2 == n || !is_word(d[j + 2]))) { *end = j + 2; return 1; }
    if (j + 10 <= n && !memcmp(d + j, "selectfont", 10)) { *end = j + 10; return 1; }
    return 0;
}

static const char *const DSC[] = {"DocumentNeededResources", "DocumentFonts", "DocumentNeededFonts", "IncludeFont",
                                  "IncludeResource", "+", NULL};

static int use_at(const uint8_t *d, size_t n, size_t i, size_t *end, struct names *cand)
{
    if (d[i] == '/' && i + 1 < n && is_alpha(d[i + 1])) {
        size_t m = i + 2;
        while (m < n && is_namec(d[m])) m++;
        for (size_t e = m; e > i + 1; e--) {      /* the longest name that a keyword follows */
            size_t j = e;
            while (j < n && is_space(d[j])) j++;
            if (keyword_at(d, n, j, end)) { add_name(cand, d + i + 1, e - i - 1); return 1; }
        }
        return 0;
    }
    if (d[i] == '%' && i + 1 < n && d[i + 1] == '%') {
        size_t j = i + 2;
        int k;
        for (k = 0; DSC[k]; k++) {
            size_t l = strlen(DSC[k]);
            if (j + l <= n && !memcmp(d + j, DSC[k], l)) { j += l; break; }
        }
        if (!DSC[k]) return 0;
        if (j < n && d[j] == ':') j++;
        while (j < n && is_space(d[j])) j++;
        if (j + 4 < n && !memcmp(d + j, "font", 4) && is_space(d[j + 4])) {
            j += 4;
            while (j < n && is_space(d[j])) j++;
        }
        size_t s = j;
        while (j < n && d[j] != '\r' && d[j] != '\n') j++;
        *end = j;
        for (size_t a = s; a < j;) {
            while (a < j && is_space(d[a])) a++;
            size_t b = a;
            while (b < j && !is_space(d[b])) b++;
            if (b > a) add_name(cand, d + a, b - a);
            a = b;
        }
        return 1;
    }
    return 0;
}

/* the job defines the font itself: "/FontName /<name>" followed by a word boundary */
static int defines(const uint8_t *ps, size_t n, const char *name)
{
    size_t l = strlen(name), s, nl;
    for (size_t i = 0; i < n; i++) {
        if (ps[i] != '/' || !fontname_at(ps, n, i, &s, &nl)) continue;
        if (s + l > n || memcmp(ps + s, name, l)) continue;
        int before = is_word(ps[s + l - 1]), after = s + l < n && is_word(ps[s + l]);
        if (before != after) return 1;
    }
    return 0;
}

uint8_t *psfont_embed(const uint8_t *ps, size_t n, psfont_lookup lookup, void *ctx, size_t *outn,
                      char *used, size_t usedlen)
{
    struct names cand = {0}, want = {0};
    uint8_t **fonts = NULL;
    size_t *flen = NULL;
    used[0] = 0;
    for (size_t i = 0; i < n;) {
        size_t end;
        if (use_at(ps, n, i, &end, &cand) && end > i) i = end;
        else i++;
    }
    /* the fonts there are and the job does not define, in the order the job names them */
    fonts = calloc((size_t)cand.n + 1, sizeof *fonts);
    flen = calloc((size_t)cand.n + 1, sizeof *flen);
    if (!fonts || !flen) goto oom;
    size_t extra = 0;
    for (int k = 0; k < cand.n; k++) {
        uint8_t *f;
        size_t fl;
        if (lookup(ctx, cand.v[k], &f, &fl) < 0) continue;
        if (defines(ps, n, cand.v[k])) { free(f); continue; }
        add_name(&want, (const uint8_t *)cand.v[k], strlen(cand.v[k]));
        fonts[want.n - 1] = f;
        while (fl && f[fl - 1] == '\n') fl--;
        flen[want.n - 1] = fl;
        extra += fl + strlen(cand.v[k]) + 64;
    }
    /* after the header comments (fonts must exist before the prolog or setup uses them) */
    size_t at = 0;
    const uint8_t *m = NULL;
    for (size_t i = 0; i + 14 <= n; i++)
        if ((i == 0 || ps[i - 1] == '\n') && !memcmp(ps + i, "%%EndComments", 13)) { m = ps + i; break; }
    if (m) {
        const uint8_t *nl = memchr(m, '\n', n - (size_t)(m - ps));
        if (nl) at = (size_t)(nl - ps) + 1;
        else m = NULL;
    }
    if (!m) {
        if (n >= 2 && ps[0] == '%' && ps[1] == '!') {
            const uint8_t *nl = memchr(ps, '\n', n);
            at = nl ? (size_t)(nl - ps) + 1 : 0;
        } else at = 0;
    }
    uint8_t *out = malloc(n + extra + 1);
    if (!out) goto oom;
    size_t o = 0;
    memcpy(out, ps, at);
    o = at;
    size_t ul = 0;
    for (int k = 0; k < want.n; k++) {
        o += (size_t)sprintf((char *)out + o, "%%%%BeginResource: font %s\n", want.v[k]);
        memcpy(out + o, fonts[k], flen[k]);
        o += flen[k];
        o += (size_t)sprintf((char *)out + o, "\n%%%%EndResource\n");
        size_t l = strlen(want.v[k]);
        if (ul + l + 3 < usedlen) {
            if (ul) { memcpy(used + ul, ", ", 2); ul += 2; }
            memcpy(used + ul, want.v[k], l);
            ul += l;
            used[ul] = 0;
        }
    }
    memcpy(out + o, ps + at, n - at);
    o += n - at;
    *outn = o;
    for (int k = 0; k < want.n; k++) free(fonts[k]);
    free(fonts); free(flen); free(cand.v); free(want.v);
    return out;
oom:
    for (int k = 0; fonts && k < want.n; k++) free(fonts[k]);
    free(fonts); free(flen); free(cand.v); free(want.v);
    return NULL;
}
