/*
 * x8proxy - give an X client an 8-bit PseudoColor screen with Sun's colormap on any
 * TrueColor X server.
 *
 * GlobalView 2.x draws for 8-bit PseudoColor framebuffers whose default colormap has
 * Sun's pixel assignment (white 0, black 1): its raster code stores ink bits as pixel
 * values and it cannot initialise a 24-bit screen.  Rather than a nested X server, this
 * proxy sits between GlobalView and the real display and rewrites the protocol, so that
 * GlobalView's windows are ordinary top-level windows on the user's desktop.
 *
 *   x8proxy [-display host:N] [-n N] [-idle SECONDS] [-geometry WxH] [-v]
 *
 * It listens on display :N (default: the first free one from 20) and prints ":N" on
 * stdout once it is ready.  After its last client has gone it exits when no new one
 * arrives for -idle seconds (default 300; 0: never).
 *
 * What is rewritten:
 *
 *   setup        The screen is presented as depth 8 with one PseudoColor visual (it
 *                keeps the id of the server's root visual, so visual ids need no
 *                translation), white pixel 0, black pixel 1, pixmap formats for depths
 *                1 and 8, and a maximum request length small enough that an expanded
 *                PutImage normally still fits in one request.  1-bit image data is
 *                presented most significant bit first, which is what GlobalView
 *                produces whatever the server says; it is bit-reversed on the way for
 *                a server that wants the other order.
 *   colormaps    They live here, 256 cells each.  Colormap requests are answered by the
 *                proxy; upstream each is replaced by a request of the same reply shape
 *                (NoOperation, or GetInputFocus when the client expects a reply), so the
 *                server's sequence of requests stays in step with the client's.
 *   pixels       Pixel values in window attributes and GCs become the TrueColor pixel of
 *                the cell's colour in the default colormap.
 *   GC function  For black and white the translation of pixels is a complement (white:
 *                0 here, all ones on the server; black: 1 here, 0 there), so each
 *                boolean function is replaced by its dual, f'(s, d) = ~f(~s, ~d): XOR
 *                becomes EQUIV, OR becomes AND and so on, and XOR carets, highlights
 *                and merges of black ink come out as on the 8-bit screen.  Plane masks
 *                become all ones.  GCs made for bitmaps are left alone: their pixels
 *                are bits.
 *   drawables    Depth-8 pixmaps become server-depth pixmaps.  PutImage of 8-bit data is
 *                expanded through the colormap, GetImage replies are mapped back to
 *                cells, GetGeometry reports depth 8.  CopyPlane from a depth-8 source
 *                tests a server bit that is set for white, so foreground and background
 *                are swapped around it.
 *   extensions   Those that carry pixels, visuals or long requests are reported absent,
 *                except MIT-SHM: shared depth-8 pixmaps live here, and a CopyArea out
 *                of one becomes expanded PutImage data for the destination.
 *
 * The proxy sometimes sends requests of its own (the second and later strips of a split
 * PutImage, the GC changes around CopyPlane, the quartz-wm workarounds).  A table maps
 * every upstream sequence number to the client's, and errors of the proxy's own
 * requests are not passed on.
 *
 * The client's byte order is used on both legs (the server answers in the order the
 * connection asked for), so one set of accessors serves both directions.
 *
 * Environment: X8PROXY_TRACE (log the protocol on stderr), X8PROXY_QUARTZ_WM and
 * X8PROXY_QUARTZ_FIXES (see the quartz-wm section).  GVX_HOME finds the runtime's
 * file-backed guest shared memory.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/ipc.h>
#include <sys/mman.h>
#include <sys/shm.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <unistd.h>
#include "../vfs/layout.h"   /* (GVX_HOST_X11_DIR, GVX_HOST_X11_LOCK) */
#include <X11/X.h>
#include <X11/Xatom.h>
#include <X11/Xauth.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>   /* (InputHint, PMinSize, PMaxSize) */

/* ------------------------------------------------------------------ logging */
static int verbose;      /* -v */
static int trace;        /* X8PROXY_TRACE */

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static void vsay(const char *fmt, va_list ap)
{
    fputs("x8proxy: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
}
static void info(const char *fmt, ...)
{
    if (!verbose) return;
    va_list ap; va_start(ap, fmt); vsay(fmt, ap); va_end(ap);
}
static void warn(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsay(fmt, ap); va_end(ap);
}
static void die(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsay(fmt, ap); va_end(ap);
    exit(1);
}
static void tracef(const char *fmt, ...)
{
    static uint64_t t0;
    uint64_t t = now_ms();
    if (!t0) t0 = t;
    fprintf(stderr, "x8proxy: %9.3f ", (double)(t - t0) / 1000);
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr);
}
static void *xalloc(size_t n)
{
    void *p = calloc(1, n ? n : 1);
    if (!p) die("out of memory");
    return p;
}

/* ------------------------------------------------------------------ byte buffers */
typedef struct { uint8_t *p; size_t off, n, cap; } buf_t;   /* the data: p[off .. off+n) */

static uint8_t *bdata(buf_t *b) { return b->p + b->off; }
static uint8_t *breserve(buf_t *b, size_t n)   /* room for n more bytes; where they go */
{
    if (b->off && (b->n == 0 || b->off + b->n + n > b->cap)) {
        memmove(b->p, b->p + b->off, b->n);
        b->off = 0;
    }
    if (b->n + n > b->cap) {
        b->cap = (b->n + n) * 2 + 4096;
        b->p = realloc(b->p, b->cap);
        if (!b->p) die("out of memory");
    }
    return b->p + b->off + b->n;
}
static void bput(buf_t *b, const void *d, size_t n)
{
    memcpy(breserve(b, n), d, n);
    b->n += n;
}
static void bdrop(buf_t *b, size_t n)
{
    b->off += n; b->n -= n;
    if (!b->n) b->off = 0;
}

/* ------------------------------------------------------------------ id -> record map */
typedef struct { uint32_t id; void *v; } slot_t;        /* v: NULL empty, TOMB deleted */
typedef struct { slot_t *s; uint32_t cap, filled, live; } map_t;
static char tomb_;
#define TOMB ((void *)&tomb_)

static uint32_t map_hash(uint32_t id) { return (id * 2654435761u) >> 12; }
static void *map_get(const map_t *m, uint32_t id)
{
    if (!m->cap) return NULL;
    for (uint32_t i = map_hash(id);; i++) {
        const slot_t *s = &m->s[i & (m->cap - 1)];
        if (!s->v) return NULL;
        if (s->v != TOMB && s->id == id) return s->v;
    }
}
static void map_set(map_t *m, uint32_t id, void *v);
static void map_grow(map_t *m)
{
    map_t n = {0};
    n.cap = 64;
    while (n.cap < m->live * 4) n.cap *= 2;
    n.s = xalloc(n.cap * sizeof *n.s);
    for (uint32_t i = 0; i < m->cap; i++)
        if (m->s[i].v && m->s[i].v != TOMB) map_set(&n, m->s[i].id, m->s[i].v);
    free(m->s);
    *m = n;
}
static void map_set(map_t *m, uint32_t id, void *v)   /* (replaces; the caller frees the old record) */
{
    if ((m->filled + 1) * 4 > m->cap * 3) map_grow(m);
    slot_t *free_slot = NULL;
    for (uint32_t i = map_hash(id);; i++) {
        slot_t *s = &m->s[i & (m->cap - 1)];
        if (!s->v) {
            if (!free_slot) { free_slot = s; m->filled++; }
            break;
        }
        if (s->v == TOMB) { if (!free_slot) free_slot = s; continue; }
        if (s->id == id) { s->v = v; return; }
    }
    free_slot->id = id; free_slot->v = v;
    m->live++;
}
static void *map_del(map_t *m, uint32_t id)   /* returns the record removed */
{
    if (!m->cap) return NULL;
    for (uint32_t i = map_hash(id);; i++) {
        slot_t *s = &m->s[i & (m->cap - 1)];
        if (!s->v) return NULL;
        if (s->v != TOMB && s->id == id) {
            void *v = s->v;
            s->v = TOMB; m->live--;
            return v;
        }
    }
}

/* ------------------------------------------------------------------ connection state */
typedef struct { uint16_t r, g, b; uint8_t used, writable; uint16_t refs; } cell_t;
typedef struct { cell_t c[256]; } cmap_t;

typedef struct {
    uint32_t func, fg, bg;   /* as the client set them */
    int mono;                /* made for a bitmap: pixels are bits and stay as they are */
} gc_t;

typedef struct {
    int toplevel, mapped;
    int override_redirect;   /* as the client set it */
    /* what the quartz-wm dialog workaround looks at */
    int transient, fixed, corrected;
    uint8_t hints[72]; size_t nhints;   /* WM_HINTS as the client last set them */
    uint32_t return_focus;
} win_t;

typedef struct {
    uint8_t *mem, *mapbase;
    size_t size, maplen;
    int shmid, refs, detached, mapped;
} shmseg_t;

typedef struct {
    shmseg_t *seg;
    uint32_t w, h;
    size_t rowbytes, offset;
} shmpix_t;

enum { RP_GEOMETRY, RP_GETIMAGE, RP_BITREV, RP_QUERYEXT, RP_LOCAL, RP_ALLOCNAMED, RP_STORENAMED };
typedef struct pend {        /* a reply the proxy has to change, replace or swallow */
    struct pend *next;
    uint16_t seq;            /* the client's sequence number */
    int kind;
    uint8_t *local; size_t nlocal;   /* RP_LOCAL: what the client gets instead */
    uint32_t cmap, pixel, flags, fmt, w, h;
} pend_t;

enum { ST_NEW, ST_SETUP, ST_RUN };
typedef struct conn {
    int cfd, sfd;
    int state, dead;
    int msb;                 /* the client's byte order is most significant first */
    buf_t cin, sin, cout, sout;

    uint16_t seq;            /* the client's last request */
    uint16_t useq;           /* the last request sent upstream */
    int primary;             /* the client's current request has been sent on (or replaced) */
    uint16_t seqmap[65536];  /* upstream sequence number -> client's */
    uint8_t own[65536];      /* upstream sequence number -> a request of the proxy's own */
    pend_t *pend, **pendtail;

    /* the server */
    uint32_t rootwin, rootvis, defcmap;
    int sdepth, sbpp, spad;  /* root depth; bits per pixel and scanline pad of its images */
    int bpad;                /* bitmap scanline pad */
    uint32_t rmask, gmask, bmask;
    int img_msb;             /* the server's image byte order */
    int bits_lsb;            /* the server's bitmap bit order is least significant first */
    uint32_t smaxreq;        /* the server's maximum request length, in 4-byte units */

    map_t cmaps, gcs, wins, pixmaps;   /* (pixmaps: id -> depth + 1) */
    map_t shms, shmpix;        /* MIT-SHM segments and the shared depth-8 pixmaps in them */
    int shmop, shmerr;              /* the extension's upstream opcode and first error */
    cmap_t *def;             /* the default colormap */
    uint32_t pal[256];       /* server pixel of each cell of it */
    uint8_t palmem[256][4];  /* the same pixels in the server's image byte order */
    int pal_ok;
    struct { uint32_t sp; uint8_t cell, ok; } back[256];   /* server pixel -> cell, a cache */

    /* quartz-wm workarounds */
    uint32_t focus_win;      /* the top-level window that last got FocusIn */
    uint32_t last_map_win; uint64_t last_map_ms;
    uint32_t raise_win; uint64_t raise_due_ms;
} conn_t;

static const char *upstream;       /* the real display */
static unsigned geom_w, geom_h;    /* -geometry */

static uint16_t r16(conn_t *c, const uint8_t *p) { return c->msb ? (p[0] << 8 | p[1]) : (p[1] << 8 | p[0]); }
static uint32_t r32(conn_t *c, const uint8_t *p)
{
    return c->msb ? ((uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3])
                  : ((uint32_t)p[3] << 24 | p[2] << 16 | p[1] << 8 | p[0]);
}
static void w16(conn_t *c, uint8_t *p, uint16_t v)
{
    if (c->msb) { p[0] = v >> 8; p[1] = v; } else { p[0] = v; p[1] = v >> 8; }
}
static void w32(conn_t *c, uint8_t *p, uint32_t v)
{
    if (c->msb) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
    else { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
}

/* ------------------------------------------------------------------ upstream requests */
/* Every request for the server goes through here.  own: the proxy's addition, not the
   client's request (or what stands in for it): its errors are dropped.  An event that
   carries the sequence number of such a request is given the number of the last request
   of the client that the server has seen by then. */
static uint8_t *send_request_reserve(conn_t *c, size_t len, int own)
{
    c->useq++;
    c->seqmap[c->useq] = (own && !c->primary) ? (uint16_t)(c->seq - 1) : c->seq;
    c->own[c->useq] = own != 0;
    if (!own) c->primary = 1;
    return breserve(&c->sout, len);
}
static void send_request_commit(conn_t *c, size_t len) { c->sout.n += len; }
static void send_request(conn_t *c, const void *q, size_t len, int own)
{
    memcpy(send_request_reserve(c, len, own), q, len);
    send_request_commit(c, len);
}
static void send_noop(conn_t *c)          /* stands in for a request without a reply */
{
    uint8_t r[4] = {127, 0, 0, 0};
    w16(c, r + 2, 1);
    send_request(c, r, 4, 0);
}
static void send_placeholder(conn_t *c)   /* ...and for one with a reply: GetInputFocus */
{
    uint8_t r[4] = {43, 0, 0, 0};
    w16(c, r + 2, 1);
    send_request(c, r, 4, 0);
}

/* ------------------------------------------------------------------ pending replies */
static pend_t *pend_add(conn_t *c, int kind)
{
    pend_t *p = xalloc(sizeof *p);
    p->seq = c->seq; p->kind = kind;
    *c->pendtail = p; c->pendtail = &p->next;
    return p;
}
static void pend_free(pend_t *p) { if (p) { free(p->local); free(p); } }
static pend_t *pend_take(conn_t *c, uint16_t seq)
{
    /* replies come in order: entries before this one belong to requests that failed */
    while (c->pend && (int16_t)(c->pend->seq - seq) < 0) {
        pend_t *p = c->pend;
        c->pend = p->next;
        pend_free(p);
    }
    pend_t *p = NULL;
    if (c->pend && c->pend->seq == seq) { p = c->pend; c->pend = p->next; }
    if (!c->pend) c->pendtail = &c->pend;
    return p;
}
static void local_reply(conn_t *c, pend_t *p, size_t extra4)   /* a zeroed reply to fill in */
{
    p->nlocal = 32 + extra4 * 4;
    p->local = xalloc(p->nlocal);
    p->local[0] = 1;
    w32(c, p->local + 4, extra4);
}
static void local_error(conn_t *c, int code, int major)   /* the client's request fails here */
{
    pend_t *p = pend_add(c, RP_LOCAL);
    p->nlocal = 32;
    p->local = xalloc(32);
    p->local[1] = code;
    p->local[10] = major;
    send_placeholder(c);
}

/* ------------------------------------------------------------------ colours */
static uint32_t scale(uint16_t v, uint32_t mask)
{
    if (!mask) return 0;
    int shift = __builtin_ctz(mask), bits = __builtin_popcount(mask);
    if (bits > 16) bits = 16;
    return ((uint32_t)(v >> (16 - bits)) << shift) & mask;
}
static uint32_t rgb_pixel(conn_t *c, const cell_t *e)
{
    return scale(e->r, c->rmask) | scale(e->g, c->gmask) | scale(e->b, c->bmask);
}
/* The server pixel of every cell.  Pixels are looked up in the default colormap:
   GlobalView draws in windows that use it. */
static const uint32_t *palette(conn_t *c)
{
    if (!c->pal_ok) {
        int n = c->sbpp / 8;
        for (int i = 0; i < 256; i++) {
            uint32_t sp = rgb_pixel(c, &c->def->c[i]);
            c->pal[i] = sp;
            for (int j = 0; j < n; j++) c->palmem[i][c->img_msb ? n - 1 - j : j] = sp >> (8 * j);
        }
        memset(c->back, 0, sizeof c->back);
        c->pal_ok = 1;
    }
    return c->pal;
}
static uint32_t spix(conn_t *c, uint32_t p) { return palette(c)[p & 255]; }

/* the cell closest to a server pixel (GetImage) */
static uint8_t cell_for(conn_t *c, uint32_t sp)
{
    const uint32_t *pal = palette(c);
    unsigned slot = (sp ^ sp >> 8 ^ sp >> 16) & 255;
    if (c->back[slot].ok && c->back[slot].sp == sp) return c->back[slot].cell;
    int best = 0; long bd = -1;
    int rs = __builtin_ctz(c->rmask), gs = __builtin_ctz(c->gmask), bs = __builtin_ctz(c->bmask);
    for (int i = 0; i < 256; i++) {
        if (!c->def->c[i].used) continue;
        uint32_t q = pal[i];
        if (q == sp) { best = i; break; }
        long dr = (long)((q & c->rmask) >> rs) - (long)((sp & c->rmask) >> rs);
        long dg = (long)((q & c->gmask) >> gs) - (long)((sp & c->gmask) >> gs);
        long db = (long)((q & c->bmask) >> bs) - (long)((sp & c->bmask) >> bs);
        long d = dr * dr + dg * dg + db * db;
        if (bd < 0 || d < bd) { best = i; bd = d; }
    }
    c->back[slot].sp = sp; c->back[slot].cell = best; c->back[slot].ok = 1;
    return best;
}

static cmap_t *cmap_new(conn_t *c, uint32_t id, int alloc_all)
{
    cmap_t *m = xalloc(sizeof *m);
    if (alloc_all)
        for (int i = 0; i < 256; i++) { m->c[i].used = 1; m->c[i].writable = 1; m->c[i].refs = 1; }
    cmap_t *old = map_get(&c->cmaps, id);
    if (old && old != c->def) free(old);
    map_set(&c->cmaps, id, m);
    return m;
}
static cmap_t *cmap_of(conn_t *c, uint32_t id)   /* (an unknown id: the default colormap) */
{
    cmap_t *m = map_get(&c->cmaps, id);
    return m ? m : c->def;
}
static void cmap_changed(conn_t *c, cmap_t *m) { if (m == c->def) c->pal_ok = 0; }

/* AllocColor: a shared read-only cell, as on a PseudoColor screen with 8 bits per gun */
static int alloc_ro(conn_t *c, cmap_t *m, uint16_t r, uint16_t g, uint16_t b)
{
    r = (r >> 8) * 0x101; g = (g >> 8) * 0x101; b = (b >> 8) * 0x101;
    for (int i = 0; i < 256; i++) {
        cell_t *e = &m->c[i];
        if (e->used && !e->writable && e->r == r && e->g == g && e->b == b) {
            if (e->refs < 0xffff) e->refs++;
            return i;
        }
    }
    for (int i = 0; i < 256; i++)
        if (!m->c[i].used) {
            m->c[i] = (cell_t){r, g, b, 1, 0, 1};
            cmap_changed(c, m);
            return i;
        }
    /* full: the closest colour there is, rather than a failure the client cannot handle */
    int best = 0; double bd = -1;
    for (int i = 0; i < 256; i++) {
        double dr = (double)m->c[i].r - r, dg = (double)m->c[i].g - g, db = (double)m->c[i].b - b;
        double d = dr * dr + dg * dg + db * db;
        if (bd < 0 || d < bd) { best = i; bd = d; }
    }
    return best;
}

/* ------------------------------------------------------------------ records */
static int pixmap_depth(conn_t *c, uint32_t id)   /* 0: not a pixmap we know (a window) */
{
    uintptr_t v = (uintptr_t)map_get(&c->pixmaps, id);
    return v ? (int)v - 1 : 0;
}
static int drawable_is_bitmap(conn_t *c, uint32_t id) { return pixmap_depth(c, id) == 1; }

static gc_t *gc_find(conn_t *c, uint32_t id) { return map_get(&c->gcs, id); }
static gc_t *gc_get(conn_t *c, uint32_t id)
{
    gc_t *g = gc_find(c, id);
    if (!g) {
        g = xalloc(sizeof *g);
        g->func = GXcopy; g->fg = 0; g->bg = 1;   /* the protocol's defaults */
        map_set(&c->gcs, id, g);
    }
    return g;
}
static win_t *win_find(conn_t *c, uint32_t id) { return map_get(&c->wins, id); }
static win_t *win_get(conn_t *c, uint32_t id)
{
    win_t *w = win_find(c, id);
    if (!w) { w = xalloc(sizeof *w); map_set(&c->wins, id, w); }
    return w;
}

/* ------------------------------------------------------------------ value lists */
/* the value for one bit of a value mask, if the request is long enough to hold it */
static int value_at(conn_t *c, const uint8_t *q, size_t len, size_t off, uint32_t mask, int bit, uint32_t *v)
{
    if (!(mask & (1u << bit))) return 0;
    size_t pos = off + 4 * (size_t)__builtin_popcount(mask & ((1u << bit) - 1));
    if (pos + 4 > len) return 0;
    *v = r32(c, q + pos);
    return 1;
}

/* CreateWindow / ChangeWindowAttributes: pixels and the colormap */
static void window_values(conn_t *c, uint8_t *q, size_t len, size_t off_mask)
{
    uint32_t mask = r32(c, q + off_mask);
    size_t pos = off_mask + 4;
    for (int bit = 0; bit < 15; bit++) {
        if (!(mask & (1u << bit))) continue;
        if (pos + 4 > len) return;
        uint8_t *v = q + pos;
        pos += 4;
        switch (bit) {
        case 1: case 3: case 8:    /* background, border and backing pixel */
            w32(c, v, spix(c, r32(c, v)));
            break;
        case 7:                    /* backing planes */
            w32(c, v, 0xffffffffu);
            break;
        case 13: {                 /* colormap: the server only knows its own */
            uint32_t id = r32(c, v);
            if (id && map_get(&c->cmaps, id)) w32(c, v, c->defcmap);
            break;
        }
        }
    }
}

/* ------------------------------------------------------------------ GCs */
/* the dual of each boolean function (see the head of the file), by function code */
static uint32_t server_func(uint32_t f)
{
    static const uint8_t dual[16] = {
        GXset, GXor, GXorReverse, GXcopy, GXorInverted, GXnoop, GXequiv, GXand,
        GXnand, GXxor, GXinvert, GXandReverse, GXcopyInverted, GXandInverted, GXnor, GXclear,
    };
    return f < 16 ? dual[f] : f;
}
static uint32_t gc_pix(conn_t *c, const gc_t *g, uint32_t p) { return g->mono ? p : spix(c, p); }

/* CreateGC (create) / ChangeGC */
static void gc_request(conn_t *c, uint8_t *q, size_t len, int create)
{
    size_t off = create ? 12 : 8;   /* of the value mask */
    uint32_t id = r32(c, q + 4);
    uint32_t mask = r32(c, q + off);
    int nv = __builtin_popcount(mask);
    gc_t *g;
    if (create) {
        free(map_del(&c->gcs, id));
        g = gc_get(c, id);
        /* a GC for a bitmap (cursor shapes, stipples, clip masks) draws bits */
        g->mono = drawable_is_bitmap(c, r32(c, q + 8));
    } else {
        g = gc_get(c, id);
    }
    if (mask >> 23 || off + 4 + 4 * (size_t)nv > len) {   /* not a request we understand */
        send_request(c, q, len, 0);
        return;
    }
    uint32_t v[23] = {0};
    const uint8_t *vals = q + off + 4;
    for (int bit = 0, k = 0; bit < 23; bit++)
        if (mask & (1u << bit)) v[bit] = r32(c, vals + 4 * k++);
    if (mask & GCFunction) g->func = v[0];
    if (mask & GCForeground) g->fg = v[2];
    if (mask & GCBackground) g->bg = v[3];
    if (g->mono) {
        send_request(c, q, len, 0);
        return;
    }
    uint32_t nmask = mask;
    if (create) nmask |= GCForeground | GCBackground;   /* the defaults are client pixels too */
    if (nmask & GCFunction) v[0] = server_func(g->func);
    if (nmask & GCPlaneMask) v[1] = 0xffffffffu;
    if (nmask & GCForeground) v[2] = spix(c, g->fg);
    if (nmask & GCBackground) v[3] = spix(c, g->bg);
    uint8_t o[16 + 4 * 23];
    memcpy(o, q, off);
    w32(c, o + off, nmask);
    size_t n = off + 4;
    for (int bit = 0; bit < 23; bit++)
        if (nmask & (1u << bit)) { w32(c, o + n, v[bit]); n += 4; }
    w16(c, o + 2, n / 4);
    send_request(c, o, n, 0);
}
/* the proxy's own ChangeGC of the pixels (server values) */
static void gc_set_pixels(conn_t *c, uint32_t id, uint32_t fg, uint32_t bg)
{
    uint8_t o[20] = {56, 0};
    w16(c, o + 2, sizeof o / 4);
    w32(c, o + 4, id);
    w32(c, o + 8, GCForeground | GCBackground);
    w32(c, o + 12, fg);
    w32(c, o + 16, bg);
    send_request(c, o, sizeof o, 1);
}

/* ------------------------------------------------------------------ images */
static uint8_t bitrev8(uint8_t b)
{
    b = (b & 0xf0) >> 4 | (b & 0x0f) << 4;
    b = (b & 0xcc) >> 2 | (b & 0x33) << 2;
    return (b & 0xaa) >> 1 | (b & 0x55) << 1;
}
static void bitrev(uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) p[i] = bitrev8(p[i]); }

static size_t padded(size_t bits, int pad) { return (bits + pad - 1) / pad * (pad / 8); }

static uint32_t get_spixel(conn_t *c, const uint8_t *s)
{
    int n = c->sbpp / 8;
    uint32_t sp = 0;
    for (int i = 0; i < n; i++) sp |= (uint32_t)s[c->img_msb ? n - 1 - i : i] << (8 * i);
    return sp;
}

static int expanded_image(conn_t *c, uint32_t drawable, uint32_t gc, const uint8_t *src, size_t crow,
                          int fmt, int left, uint32_t w, uint32_t h, int16_t dstx, int16_t dsty, int own)
{
    (void)palette(c);   /* palmem is valid even when the colormap has changed */
    size_t srow = padded((size_t)w * c->sbpp, c->spad);
    size_t rows = ((size_t)c->smaxreq * 4 - 24) / srow;   /* that fit in one request */
    if (!rows) {
        warn("PutImage: a row of %u pixels does not fit in a request for this server", w);
        return 0;
    }
    if (rows > h) rows = h;
    int bpp = c->sbpp / 8;
    size_t rowpix = (size_t)w * bpp, rowpad = srow - rowpix;
    for (uint32_t y0 = 0; y0 < h; y0 += rows) {
        uint32_t nr = h - y0 < rows ? h - y0 : (uint32_t)rows;
        size_t data = srow * nr, aligned = (data + 3) & ~(size_t)3;
        size_t n = 24 + aligned;
        uint8_t *o = send_request_reserve(c, n, own || y0 != 0);
        memset(o, 0, 24);
        o[0] = 72; o[1] = ZPixmap;
        w16(c, o + 2, n / 4);
        w32(c, o + 4, drawable);
        w32(c, o + 8, gc);
        w16(c, o + 12, w);
        w16(c, o + 14, nr);
        w16(c, o + 16, dstx);
        w16(c, o + 18, (uint16_t)(dsty + (int)y0));
        o[20] = 0; o[21] = c->sdepth;
        for (uint32_t y = y0; y < y0 + nr; y++) {
            uint8_t *row = o + 24 + (size_t)(y - y0) * srow;
            if (fmt == ZPixmap) {
                const uint8_t *s = src + (size_t)y * crow;
                if (bpp == 4) {
                    for (uint32_t x = 0; x < w; x++) memcpy(row + 4 * x, c->palmem[s[x]], 4);
                } else {
                    uint8_t *d = row;
                    for (uint32_t x = 0; x < w; x++, d += bpp) memcpy(d, c->palmem[s[x]], bpp);
                }
            } else {
                uint32_t x = 0;
                for (; x + 8 <= w; x += 8) {
                    /* the eight planes as rows of an 8x8 bit matrix, then its transpose:
                       one byte for every pixel, its bits in the planes' order */
                    uint64_t m = 0;
                    uint32_t bx = x + left;
                    for (int pl = 0; pl < 8; pl++) {
                        const uint8_t *plane = src + ((size_t)pl * h + y) * crow + (bx >> 3);
                        int sh = bx & 7;
                        uint8_t bits = plane[0];
                        if (sh) bits = (bits << sh) | (plane[1] >> (8 - sh));
                        m |= (uint64_t)bits << (56 - 8 * pl);
                    }
                    uint64_t t = (m ^ (m >> 7)) & 0x00aa00aa00aa00aaULL; m ^= t ^ (t << 7);
                    t = (m ^ (m >> 14)) & 0x0000cccc0000ccccULL; m ^= t ^ (t << 14);
                    t = (m ^ (m >> 28)) & 0x00000000f0f0f0f0ULL; m ^= t ^ (t << 28);
                    uint8_t *d = row + (size_t)x * bpp;
                    for (int i = 0; i < 8; i++, d += bpp) {
                        uint8_t px = m >> (56 - 8 * i);
                        if (bpp == 4) memcpy(d, c->palmem[px], 4);
                        else memcpy(d, c->palmem[px], bpp);
                    }
                }
                for (; x < w; x++) {
                    uint8_t px = 0;
                    uint32_t bx = x + left;
                    for (int pl = 0; pl < 8; pl++) {
                        const uint8_t *plane = src + ((size_t)pl * h + y) * crow;
                        px |= ((plane[bx >> 3] >> (7 - (bx & 7))) & 1) << (7 - pl);
                    }
                    uint8_t *d = row + (size_t)x * bpp;
                    if (bpp == 4) memcpy(d, c->palmem[px], 4);
                    else memcpy(d, c->palmem[px], bpp);
                }
            }
            if (rowpad) memset(row + rowpix, 0, rowpad);
        }
        if (aligned != data) memset(o + 24 + data, 0, aligned - data);
        send_request_commit(c, n);   /* (the strips after the first are the proxy's own) */
    }
    return 1;
}

static void put_image(conn_t *c, uint8_t *q, size_t len)
{
    int fmt = q[1], left = q[20], depth = q[21];
    uint32_t w = r16(c, q + 12), h = r16(c, q + 14);
    if (depth != 8 || (fmt != ZPixmap && fmt != XYPixmap)) {
        /* 1-bit data, whatever its format: only the bit order may need changing */
        if (c->bits_lsb && (fmt == XYBitmap || depth == 1)) bitrev(q + 24, len - 24);
        send_request(c, q, len, 0);
        return;
    }
    if (!w || !h) { send_noop(c); return; }
    /* 8-bit pixels (ZPixmap) or 8 bitmaps, the most significant plane first (XYPixmap) */
    size_t crow = fmt == ZPixmap ? padded((size_t)w * 8, 32) : padded((size_t)w + left, c->bpad);
    if (24 + crow * h * (fmt == ZPixmap ? 1 : 8) > len) {   /* short: the server will say so */
        send_request(c, q, len, 0);
        return;
    }
    if (!expanded_image(c, r32(c, q + 4), r32(c, q + 8), q + 24, crow, fmt, left, w, h,
                        (int16_t)r16(c, q + 16), (int16_t)r16(c, q + 18), 0))
        send_noop(c);
}


/* ------------------------------------------------------------------ MIT-SHM */
/* GlobalView keeps its raster in a shared depth-8 pixmap when MIT-SHM is there and then
   blits with CopyArea.  The server cannot copy that pixmap into its TrueColor windows,
   so the shared segment and pixmap live here; a CopyArea out of one becomes expanded
   PutImage data for the destination. */
static uint32_t file32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }   /* the runtime writes host-endian words */

/* The runtime implements the guest's SysV shared memory as files in run/shm
   (macOS cannot hold PCR's arenas in real SysV segments).  An id that is not a
   host SysV segment is therefore looked up there and mapped from its arena. */
static uint8_t *gvx_shm_map(uint32_t shmid, size_t *sz, uint8_t **basep, size_t *lenp)
{
    const char *home = getenv("GVX_HOME");
    if (!home || !*home) return MAP_FAILED;
    char p[1024];
    snprintf(p, sizeof p, "%s/run/shm/%d", home, (int)shmid);   /* runtime/rt_shm.c's shm_path */
    uint8_t meta[16];
    int fd = open(p, O_RDONLY);
    if (fd < 0) return MAP_FAILED;
    ssize_t n = read(fd, meta, sizeof meta);
    close(fd);
    if (n != (ssize_t)sizeof meta || file32(meta) != 0x47534d31u) return MAP_FAILED;
    uint32_t size = file32(meta + 4), base = file32(meta + 8), arena = file32(meta + 12);
    if (!size || !base || !arena) return MAP_FAILED;
    snprintf(p, sizeof p, "%s/run/shm/arena.%u", home, arena);
    fd = open(p, O_RDWR);
    if (fd < 0) return MAP_FAILED;
    long pg = sysconf(_SC_PAGESIZE);
    if (pg <= 0) pg = 4096;
    uint64_t lo = (uint64_t)base & ~((uint64_t)pg - 1);
    size_t edge = (size_t)(base - lo), len = size + edge;
    uint8_t *mem = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)lo);
    close(fd);
    if (mem == MAP_FAILED) return MAP_FAILED;
    *sz = size;
    *basep = mem;
    *lenp = len;
    return mem + edge;
}

static void shmseg_unmap(shmseg_t *s)
{
    if (s->mapped) munmap(s->mapbase, s->maplen);
    else shmdt(s->mem);
}
static void shmseg_close(shmseg_t *s)
{
    if (!s->detached || s->refs) return;
    shmseg_unmap(s);
    free(s);
}
static void shmpix_release(conn_t *c, shmpix_t *p)
{
    if (!p) return;
    shmseg_t *s = p->seg;
    if (s && s->refs > 0) s->refs--;
    free(p);
    if (s) shmseg_close(s);
    (void)c;
}

static int shm_error(conn_t *c, int code)
{
    local_error(c, code, c->shmop);
    return 1;
}

static void shm_request(conn_t *c, uint8_t *q, size_t len)
{
    int minor = q[1];
    if (minor == 0) {   /* QueryVersion: shared pixmaps are the proxy's, whatever the server has */
        pend_t *p = pend_add(c, RP_LOCAL);
        local_reply(c, p, 0);
        p->local[1] = 1;       /* shared pixmaps */
        w16(c, p->local + 8, 1);
        w16(c, p->local + 10, 1);
        p->local[16] = ZPixmap;
        send_placeholder(c);
        return;
    }
    if (minor == 1 && len >= 16) {   /* Attach */
        uint32_t id = r32(c, q + 4), shmid = r32(c, q + 8);
        int ro = q[12];
        size_t size = 0, maplen = 0;
        uint8_t *mapbase = NULL;
        int mapped = 0;
        uint8_t *mem = shmat((int)shmid, NULL, ro ? SHM_RDONLY : 0);
        if (mem != (uint8_t *)-1) {
            struct shmid_ds ds;
            if (shmctl((int)shmid, IPC_STAT, &ds) < 0) { shmdt(mem); mem = (uint8_t *)-1; }
            else size = ds.shm_segsz;
        }
        if (mem == (uint8_t *)-1) {
            mem = gvx_shm_map(shmid, &size, &mapbase, &maplen);
            mapped = mem != MAP_FAILED;
        }
        if (mem == (uint8_t *)-1 || mem == MAP_FAILED) { shm_error(c, c->shmerr ? c->shmerr : BadAccess); return; }
        shmseg_t *old = map_del(&c->shms, id);
        if (old) { old->detached = 1; shmseg_close(old); }
        shmseg_t *s = xalloc(sizeof *s);
        s->mem = mem; s->size = size; s->shmid = (int)shmid; s->mapped = mapped;
        s->mapbase = mapbase; s->maplen = maplen;
        map_set(&c->shms, id, s);
        send_noop(c);
        return;
    }
    if (minor == 2 && len >= 8) {   /* Detach */
        shmseg_t *s = map_del(&c->shms, r32(c, q + 4));
        if (s) { s->detached = 1; shmseg_close(s); }
        send_noop(c);
        return;
    }
    if (minor == 5 && len >= 28) {   /* CreatePixmap */
        uint32_t pid = r32(c, q + 4), drawable = r32(c, q + 8);
        uint32_t w = r16(c, q + 12), h = r16(c, q + 14);
        int depth = q[16];
        uint32_t segid = r32(c, q + 20), offset = r32(c, q + 24);
        shmseg_t *s = map_get(&c->shms, segid);
        if (!s || depth != 8 || !w || !h) { shm_error(c, c->shmerr ? c->shmerr : BadValue); return; }
        size_t rowbytes = padded((size_t)w * 8, 32);   /* the depth-8 format the setup advertises */
        if (offset > s->size || rowbytes > (s->size - offset) / h) {
            shm_error(c, c->shmerr ? c->shmerr : BadValue);
            return;
        }
        shmpix_release(c, map_del(&c->shmpix, pid));
        shmpix_t *sp = xalloc(sizeof *sp);
        sp->seg = s; sp->w = w; sp->h = h; sp->rowbytes = rowbytes; sp->offset = offset;
        s->refs++;
        map_set(&c->shmpix, pid, sp);
        map_set(&c->pixmaps, pid, (void *)(uintptr_t)(8 + 1));
        uint8_t cp[16] = {53, (uint8_t)c->sdepth};
        w16(c, cp + 2, sizeof cp / 4);
        w32(c, cp + 4, pid);
        w32(c, cp + 8, drawable);
        w16(c, cp + 12, w);
        w16(c, cp + 14, h);
        send_request(c, cp, sizeof cp, 1);
        send_noop(c);
        return;
    }
    /* PutImage, GetImage and the newer segment requests would carry pixels past the
       translation.  GlobalView uses only the pixmap interface. */
    shm_error(c, BadImplementation);
}

/* CopyArea from a shared depth-8 pixmap: clip it to the pixmap and expand the pixels
   there into a PutImage for the destination. */
static int shm_copy_area(conn_t *c, uint8_t *q)
{
    shmpix_t *sp = map_get(&c->shmpix, r32(c, q + 4));
    if (!sp) return 0;
    int sx = (int16_t)r16(c, q + 16), sy = (int16_t)r16(c, q + 18);
    int dx = (int16_t)r16(c, q + 20), dy = (int16_t)r16(c, q + 22);
    int w = r16(c, q + 24), h = r16(c, q + 26);
    if (sx < 0) { w += sx; dx -= sx; sx = 0; }
    if (sy < 0) { h += sy; dy -= sy; sy = 0; }
    if (sx + w > (int)sp->w) w = (int)sp->w - sx;
    if (sy + h > (int)sp->h) h = (int)sp->h - sy;
    if (w <= 0 || h <= 0 || sx >= (int)sp->w || sy >= (int)sp->h) { send_noop(c); return 1; }
    const uint8_t *src = sp->seg->mem + sp->offset + (size_t)sy * sp->rowbytes + sx;
    if (!expanded_image(c, r32(c, q + 8), r32(c, q + 12), src, sp->rowbytes,
                        ZPixmap, 0, w, h, dx, dy, 0))
        send_noop(c);
    return 1;
}

/* the server's ZPixmap answer to a GetImage on a depth-8 drawable -> what the client asked for */
static void getimage_reply(conn_t *c, const pend_t *p, const uint8_t *r, size_t len)
{
    uint32_t w = p->w, h = p->h, planes = p->pixel & 255;
    size_t srow = padded((size_t)w * c->sbpp, c->spad);
    if (srow && (len - 32) / srow < h) h = (len - 32) / srow;   /* (never: a short reply) */
    size_t n;
    uint8_t *o;
    if (p->fmt == XYPixmap) {   /* a bitmap for each plane the mask selects, the highest first */
        size_t brow = padded(w, c->bpad);
        size_t plane_size = brow * h;
        n = 32 + ((plane_size * __builtin_popcount(planes) + 3) & ~(size_t)3);
        o = xalloc(n);
        int k = 0;
        for (int pl = 7; pl >= 0; pl--) {
            if (!(planes & (1u << pl))) continue;
            uint8_t *dst = o + 32 + plane_size * k++;
            for (uint32_t y = 0; y < h; y++)
                for (uint32_t x = 0; x < w; x++) {
                    uint32_t sp = get_spixel(c, r + 32 + y * srow + (size_t)x * (c->sbpp / 8));
                    if ((cell_for(c, sp) >> pl) & 1) dst[y * brow + (x >> 3)] |= 0x80 >> (x & 7);
                }
        }
    } else {
        size_t crow = padded((size_t)w * 8, 32);
        n = 32 + crow * h;
        o = xalloc(n);
        for (uint32_t y = 0; y < h; y++)
            for (uint32_t x = 0; x < w; x++) {
                uint32_t sp = get_spixel(c, r + 32 + y * srow + (size_t)x * (c->sbpp / 8));
                o[32 + y * crow + x] = cell_for(c, sp) & planes;
            }
    }
    memcpy(o, r, 32);
    o[1] = 8;   /* depth */
    w32(c, o + 4, (n - 32) / 4);
    bput(&c->cout, o, n);
    free(o);
}

/* ------------------------------------------------------------------ quartz-wm */
/*
 * Workarounds for XQuartz's window manager, each of which can be switched off:
 *
 *   raise     GlobalView replaces some windows (directory listings) instead of redrawing
 *             them: it maps the new one and unmaps the old a few milliseconds later.
 *             quartz-wm then leaves the new window below others, so the proxy raises it
 *             shortly after the unmap.
 *   dialog    GlobalView's fixed-size transient windows (property sheets and the like)
 *             are globally active: their WM_HINTS say the window manager should not set
 *             the input focus.  quartz-wm swallows the click that activates an
 *             unfocused window, so every click in such a dialog was an activation
 *             click; and its reparenting made rounds of ConfigureNotify and Expose that
 *             GlobalView's processes waited on for each other.  Such a window is made
 *             override-redirect, which keeps quartz-wm away from it, and its WM_HINTS
 *             are changed to let the window manager set the focus.  Windows that
 *             GlobalView itself made override-redirect are left alone.
 *   refocus   quartz-wm sets the focus with RevertToNone, so when a dialog that had the
 *             focus goes away the focus is None and the next click on its owner is
 *             swallowed again.  The focus is given back to the window that had it
 *             before.
 *
 * X8PROXY_QUARTZ_WM=1 or =0 says whether quartz-wm is there; otherwise it is detected:
 * when the proxy starts and, on XQuartz, again whenever a workaround would be needed until
 * it is found.  An XQuartz that has just been started accepts connections well before its
 * quartz-wm runs, so its absence at the start says nothing about the session.
 * X8PROXY_QUARTZ_FIXES is a list of the names above (or "none") to apply fewer than all.
 */
enum { QZ_RAISE = 1, QZ_DIALOG = 2, QZ_REFOCUS = 4 };
static int quartz;           /* the workarounds in force */
static int quartz_pending;   /* quartz-wm was not there yet, but may still come */

static int quiet_xerror(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }
static int property_exists(Display *d, Window w, Atom property)
{
    Atom type = None;
    int format;
    unsigned long nitems, after;
    unsigned char *data = NULL;
    int ok = XGetWindowProperty(d, w, property, 0, 0, False, AnyPropertyType,
                                &type, &format, &nitems, &after, &data) == Success && type != None;
    if (data) XFree(data);
    return ok;
}
static Window window_property(Display *d, Window w, Atom property)
{
    Atom type = None;
    int format;
    unsigned long nitems, after;
    unsigned char *data = NULL;
    Window v = None;
    if (XGetWindowProperty(d, w, property, 0, 1, False, XA_WINDOW,
                           &type, &format, &nitems, &after, &data) == Success &&
        type == XA_WINDOW && format == 32 && nitems >= 1 && data)
        v = (Window)((unsigned long *)data)[0];
    if (data) XFree(data);
    return v;
}
/* quartz-wm does not name itself.  What tells it apart: the server is XQuartz (the root
   has _NATIVE_SCREEN_ORIGIN) and there is a _NET_SUPPORTING_WM_CHECK window without
   _NET_WM_NAME, which any other EWMH window manager sets. */
enum { QWM_NEVER, QWM_NOT_YET, QWM_PRESENT };   /* NEVER: the server is not XQuartz */
static int detect_quartz_wm(void)
{
    /* Not every libX11 takes a launchd socket path before :N.  One that does must be given
       it: the server behind the socket need not be the one at /tmp/.X11-unix/XN. */
    const char *colon = strrchr(upstream, ':');
    Display *d = strncmp(upstream, "unix:", 5) ? XOpenDisplay(upstream) : NULL;
    if (!d && colon && (!strncmp(upstream, "unix:", 5) || upstream[0] == '/')) d = XOpenDisplay(colon);
    if (!d) return QWM_NOT_YET;
    XSetErrorHandler(quiet_xerror);
    Window root = DefaultRootWindow(d);
    Atom origin = XInternAtom(d, "_NATIVE_SCREEN_ORIGIN", True);
    Atom check_atom = XInternAtom(d, "_NET_SUPPORTING_WM_CHECK", True);
    Atom wm_name = XInternAtom(d, "_NET_WM_NAME", True);
    int found = QWM_NEVER;
    if (origin && property_exists(d, root, origin)) {
        Window check = check_atom ? window_property(d, root, check_atom) : None;
        found = check != None && !(wm_name && property_exists(d, check, wm_name)) ? QWM_PRESENT : QWM_NOT_YET;
    }
    XCloseDisplay(d);
    return found;
}
static void quartz_found(int found)
{
    const char *fixes = getenv("X8PROXY_QUARTZ_FIXES");
    quartz_pending = found == QWM_NOT_YET;
    if (found == QWM_PRESENT) {
        quartz = QZ_RAISE | QZ_DIALOG | QZ_REFOCUS;
        if (fixes)
            quartz = (strstr(fixes, "raise") ? QZ_RAISE : 0) | (strstr(fixes, "dialog") ? QZ_DIALOG : 0) |
                     (strstr(fixes, "refocus") ? QZ_REFOCUS : 0);
    }
}
static void quartz_report(void (*say)(const char *, ...), const char *what)
{
    say("quartz-wm %s; workarounds:%s%s%s%s", what, quartz & QZ_RAISE ? " raise" : "",
        quartz & QZ_DIALOG ? " dialog" : "", quartz & QZ_REFOCUS ? " refocus" : "", quartz ? "" : " none");
}
static void quartz_init(void)
{
    const char *force = getenv("X8PROXY_QUARTZ_WM");
    int found = force && !strcmp(force, "1") ? QWM_PRESENT : force && !strcmp(force, "0") ? QWM_NEVER : detect_quartz_wm();
    quartz_found(found);
    /* on XQuartz always in the log: which launches had the workarounds, and from when */
    quartz_report(found == QWM_NEVER ? info : warn,
                  found == QWM_PRESENT ? "present" : found == QWM_NEVER ? "absent" : "not there yet");
}
/* Is this workaround in force?  Asked when it is about to be needed.  While a client has
   the server grabbed, a new connection would wait for the proxy, and the proxy for it. */
static conn_t *grabber;
static int quartz_wants(int fix)
{
    if (quartz_pending && !grabber) {
        quartz_found(detect_quartz_wm());
        if (quartz) quartz_report(warn, "present now");
    }
    return quartz & fix;
}

/* dialog: called after the client has changed one of the properties that decide, and before
   it maps a window (quartz-wm may have come in between) */
static void quartz_correct_dialog(conn_t *c, uint32_t id)
{
    win_t *w = win_find(c, id);
    if (!w || w->corrected) return;
    if (!w->transient || !w->fixed || w->override_redirect || w->nhints < 8) return;
    if (!(r32(c, w->hints) & InputHint) || r32(c, w->hints + 4) != 0) return;
    if (!quartz_wants(QZ_DIALOG)) return;

    uint8_t p[24 + sizeof w->hints] = {18, PropModeReplace};   /* ChangeProperty */
    size_t n = 24 + w->nhints;
    w16(c, p + 2, n / 4);
    w32(c, p + 4, id);
    w32(c, p + 8, XA_WM_HINTS);
    w32(c, p + 12, XA_WM_HINTS);
    p[16] = 32;
    w32(c, p + 20, w->nhints / 4);
    memcpy(p + 24, w->hints, w->nhints);
    w32(c, p + 24 + 4, 1);   /* input: True */
    send_request(c, p, n, 1);

    uint8_t a[16] = {2, 0};   /* ChangeWindowAttributes */
    w16(c, a + 2, sizeof a / 4);
    w32(c, a + 4, id);
    w32(c, a + 8, CWOverrideRedirect);
    w32(c, a + 12, 1);
    send_request(c, a, sizeof a, 1);

    w->corrected = 1;
    if (trace) tracef("quartz: dialog %#x made override-redirect, WM_HINTS input set", id);
}

/* refocus: remember what a corrected dialog took the focus from... */
static void quartz_focus_in(conn_t *c, uint32_t id)
{
    win_t *w = win_find(c, id);
    if (!w || !w->toplevel || c->focus_win == id) return;
    if (w->corrected && !w->return_focus) w->return_focus = c->focus_win;
    c->focus_win = id;
}
/* ...and which window to give it back to when the dialog is unmapped or destroyed */
static uint32_t quartz_return_focus(conn_t *c, uint32_t id, win_t *w)
{
    if (!(quartz & QZ_REFOCUS) || !w->corrected || c->focus_win != id) return 0;
    uint32_t to = w->return_focus;
    w->return_focus = 0;
    win_t *t = to ? win_find(c, to) : NULL;
    return t && t->mapped ? to : 0;
}
static void quartz_set_focus(conn_t *c, uint32_t id)
{
    uint8_t r[12] = {42, RevertToNone};   /* SetInputFocus */
    w16(c, r + 2, sizeof r / 4);
    w32(c, r + 4, id);
    w32(c, r + 8, CurrentTime);
    send_request(c, r, sizeof r, 1);
    c->focus_win = id;
    if (trace) tracef("quartz: focus returned to %#x", id);
}

/* raise: a top-level window was unmapped just after another was mapped */
static void quartz_unmapped(conn_t *c, uint32_t id)
{
    uint64_t now = now_ms();
    win_t *last = c->last_map_win ? win_find(c, c->last_map_win) : NULL;
    if (last && c->last_map_win != id && last->mapped && now - c->last_map_ms <= 100 && quartz_wants(QZ_RAISE)) {
        c->raise_win = c->last_map_win;
        c->raise_due_ms = now + 20;   /* once quartz-wm has dealt with the unmap */
    }
}
static void quartz_raise_due(conn_t *c)
{
    uint32_t id = c->raise_win;
    c->raise_win = 0;
    win_t *w = win_find(c, id);
    if (!w || !w->toplevel || !w->mapped) return;
    uint8_t r[16] = {12, 0};   /* ConfigureWindow */
    w16(c, r + 2, sizeof r / 4);
    w32(c, r + 4, id);
    w16(c, r + 8, CWStackMode);
    w32(c, r + 12, Above);
    send_request(c, r, sizeof r, 1);
    if (trace) tracef("quartz: raised replacement window %#x", id);
}

/* ------------------------------------------------------------------ window tracking */
/* Which windows are top-level, mapped, override-redirect.  Returns a window to give the
   input focus to once the request has been sent on (quartz-wm refocus), or 0. */
static uint32_t track_window(conn_t *c, const uint8_t *q, size_t len)
{
    uint32_t id = r32(c, q + 4), v;
    win_t *w;
    switch (q[0]) {
    case 1:    /* CreateWindow */
        free(map_del(&c->wins, id));
        w = win_get(c, id);
        w->toplevel = r32(c, q + 8) == c->rootwin;
        if (value_at(c, q, len, 32, r32(c, q + 28), 9, &v)) w->override_redirect = v != 0;
        break;
    case 2:    /* ChangeWindowAttributes */
        if ((w = win_find(c, id)) && value_at(c, q, len, 12, r32(c, q + 8), 9, &v)) w->override_redirect = v != 0;
        break;
    case 4: {  /* DestroyWindow */
        uint32_t refocus = 0;
        if ((w = win_find(c, id))) refocus = quartz_return_focus(c, id, w);
        free(map_del(&c->wins, id));
        if (c->last_map_win == id) c->last_map_win = 0;
        if (c->raise_win == id) c->raise_win = 0;
        if (c->focus_win == id && !refocus) c->focus_win = 0;
        return refocus;
    }
    case 7:    /* ReparentWindow */
        w = win_get(c, id);
        w->toplevel = r32(c, q + 8) == c->rootwin;
        if (!w->toplevel) w->mapped = 0;
        break;
    case 8:    /* MapWindow */
        if ((w = win_find(c, id)) && w->toplevel) {
            w->mapped = 1;
            c->last_map_win = id;
            c->last_map_ms = now_ms();
        }
        break;
    case 10: { /* UnmapWindow */
        uint32_t refocus = 0;
        if ((w = win_find(c, id))) {
            refocus = quartz_return_focus(c, id, w);
            if (w->toplevel) {
                w->mapped = 0;
                quartz_unmapped(c, id);
            }
        }
        if (c->last_map_win == id) c->last_map_win = 0;
        return refocus;
    }
    }
    return 0;
}

/* ChangeProperty: the hints the dialog workaround decides by */
static int track_property(conn_t *c, const uint8_t *q, size_t len)
{
    uint32_t id = r32(c, q + 4), prop = r32(c, q + 8), n32 = r32(c, q + 20);
    const uint8_t *data = q + 24;
    if (prop != XA_WM_HINTS && prop != XA_WM_NORMAL_HINTS && prop != XA_WM_TRANSIENT_FOR) return 0;
    if (q[1] != PropModeReplace || q[16] != 32 || n32 > (len - 24) / 4) return 0;
    win_t *w = win_get(c, id);
    if (prop == XA_WM_HINTS) {
        w->nhints = n32 >= 2 && n32 * 4 <= sizeof w->hints ? n32 * 4 : 0;
        memcpy(w->hints, data, w->nhints);
        w->corrected = 0;
    } else if (prop == XA_WM_NORMAL_HINTS) {
        if (n32 < 9) return 0;
        uint32_t flags = r32(c, data);
        uint32_t minw = r32(c, data + 20), minh = r32(c, data + 24);
        uint32_t maxw = r32(c, data + 28), maxh = r32(c, data + 32);
        w->fixed = (flags & (PMinSize | PMaxSize)) == (PMinSize | PMaxSize) && minw && minw == maxw && minh == maxh;
    } else {
        w->transient = 1;
    }
    return 1;
}

/* ------------------------------------------------------------------ requests */
/* Extensions whose requests carry pixel data, visuals or picture formats that would get
   past the translation, and the one for requests longer than the proxy presents. */
static int hidden_extension(const uint8_t *name, size_t n)
{
    static const char *const hide[] = {
        "BIG-REQUESTS", "RENDER", "Composite", "GLX", "XVideo", "XVideo-MotionCompensation",
        "DOUBLE-BUFFER", "Present", "DRI2", "DRI3",
    };
    for (size_t i = 0; i < sizeof hide / sizeof *hide; i++)
        if (strlen(hide[i]) == n && !memcmp(hide[i], name, n)) return 1;
    return 0;
}

/* the fixed part, in bytes, of the requests the proxy looks into; a shorter one is sent
   on as it is, for the server to refuse */
static size_t min_length(int op)
{
    switch (op) {
    case 1: return 32;
    case 2: case 12: case 56: case 80: case 85: case 86: case 88: case 92: return 12;
    case 7: case 53: case 55: case 57: case 78: case 84: case 87: case 90: return 16;
    case 18: case 72: return 24;
    case 62: return 28;
    case 63: return 32;
    case 73: return 20;
    case 4: case 8: case 10: case 14: case 54: case 60: case 79: case 81: case 82: case 89: case 91: case 98: return 8;
    }
    return 4;
}

static void trace_request(conn_t *c, const uint8_t *q, size_t len)
{
    int op = q[0];
    char s[256];
    int n = snprintf(s, sizeof s, "req %u seq %u len %zu sub %u", op, c->seq, len, q[1]);
    if (len >= 8 && ((op >= 2 && op <= 15) || (op >= 18 && op <= 20) || op == 25 || op == 42))
        n += snprintf(s + n, sizeof s - n, " win %#x", r32(c, q + 4));
    if (len >= 12 && op >= 18 && op <= 20) n += snprintf(s + n, sizeof s - n, " atom %u", r32(c, q + 8));
    if (len >= 12 && op == 2) n += snprintf(s + n, sizeof s - n, " mask %#x", r32(c, q + 8));
    if (len >= 16 && (op == 62 || op == 63)) {
        int d = pixmap_depth(c, r32(c, q + 4));
        n += snprintf(s + n, sizeof s - n, " src %#x (depth %d) dst %#x", r32(c, q + 4), d ? d : 8, r32(c, q + 8));
    }
    /* drawing requests name their GC at +8, CopyArea and CopyPlane at +12 */
    uint32_t gcid = len >= 12 && op >= 64 && op <= 77 ? r32(c, q + 8) : len >= 16 && (op == 62 || op == 63) ? r32(c, q + 12) : 0;
    gc_t *g = gcid ? gc_find(c, gcid) : NULL;
    if (g) snprintf(s + n, sizeof s - n, " gc %#x func %u fg %u bg %u", gcid, g->func, g->fg, g->bg);
    tracef("%s", s);
}

static void handle_request(conn_t *c, uint8_t *q, size_t len)
{
    int op = q[0];
    c->seq++;
    c->primary = 0;
    if (trace) trace_request(c, q, len);
    if (len < min_length(op)) {
        send_request(c, q, len, 0);
        return;
    }
    uint32_t refocus = track_window(c, q, len);

    if (c->shmop && op == c->shmop) {
        shm_request(c, q, len);
        return;
    }

    switch (op) {
    case 1:     /* CreateWindow */
        if (q[1] == 8) q[1] = 0;   /* depth: as the parent's */
        window_values(c, q, len, 28);
        break;
    case 2:     /* ChangeWindowAttributes */
        window_values(c, q, len, 8);
        break;
    case 8:     /* MapWindow */
        quartz_correct_dialog(c, r32(c, q + 4));
        break;
    case 36:    /* GrabServer */
        grabber = c;
        break;
    case 37:    /* UngrabServer */
        if (grabber == c) grabber = NULL;
        break;
    case 14:    /* GetGeometry */
        pend_add(c, RP_GEOMETRY);
        break;
    case 18:    /* ChangeProperty */
        if (track_property(c, q, len)) {
            send_request(c, q, len, 0);
            quartz_correct_dialog(c, r32(c, q + 4));
            return;
        }
        break;

    case 53:    /* CreatePixmap */
        map_set(&c->pixmaps, r32(c, q + 4), (void *)(uintptr_t)(q[1] + 1));
        if (q[1] == 8) q[1] = c->sdepth;
        break;
    case 54:    /* FreePixmap */
        map_del(&c->pixmaps, r32(c, q + 4));
        shmpix_release(c, map_del(&c->shmpix, r32(c, q + 4)));
        break;
    case 55:    /* CreateGC */
        gc_request(c, q, len, 1);
        return;
    case 56:    /* ChangeGC */
        gc_request(c, q, len, 0);
        return;
    case 57: {  /* CopyGC */
        gc_t *s = gc_get(c, r32(c, q + 4)), *d = gc_get(c, r32(c, q + 8));
        uint32_t m = r32(c, q + 12);
        if (m & GCFunction) d->func = s->func;
        if (m & GCForeground) d->fg = s->fg;
        if (m & GCBackground) d->bg = s->bg;
        break;
    }
    case 60:    /* FreeGC */
        free(map_del(&c->gcs, r32(c, q + 4)));
        break;
    case 62:    /* CopyArea */
        if (shm_copy_area(c, q)) return;
        break;
    case 63: {  /* CopyPlane */
        uint32_t gcid = r32(c, q + 12);
        if (drawable_is_bitmap(c, r32(c, q + 4))) break;
        /* From a depth-8 source GlobalView means the ink plane: set for black.  On the
           server a bit of the pixel is set for white, so the GC's pixels change places. */
        gc_t *g = gc_get(c, gcid);
        uint32_t fg = gc_pix(c, g, g->fg), bg = gc_pix(c, g, g->bg);
        gc_set_pixels(c, gcid, bg, fg);
        w32(c, q + 28, 1u << (31 - __builtin_clz(c->gmask)));
        send_request(c, q, len, 0);
        gc_set_pixels(c, gcid, fg, bg);
        return;
    }
    case 72:    /* PutImage */
        put_image(c, q, len);
        return;
    case 73: {  /* GetImage */
        uint32_t d = r32(c, q + 4);
        if (!drawable_is_bitmap(c, d)) {
            pend_t *p = pend_add(c, RP_GETIMAGE);
            p->fmt = q[1]; p->w = r16(c, q + 12); p->h = r16(c, q + 14);
            p->pixel = r32(c, q + 16);   /* the plane mask */
            q[1] = ZPixmap;
            w32(c, q + 16, 0xffffffffu);
        } else if (c->bits_lsb) {
            pend_add(c, RP_BITREV);
        }
        break;
    }

    case 78: {  /* CreateColormap */
        uint32_t id = r32(c, q + 4);
        if (id != c->defcmap) cmap_new(c, id, q[1] == AllocAll);
        send_noop(c);
        return;
    }
    case 79: {  /* FreeColormap */
        uint32_t id = r32(c, q + 4);
        if (id != c->defcmap) free(map_del(&c->cmaps, id));
        send_noop(c);
        return;
    }
    case 80: {  /* CopyColormapAndFree */
        uint32_t id = r32(c, q + 4);
        cmap_t *src = cmap_of(c, r32(c, q + 8));
        if (id != c->defcmap) { cmap_t copy = *src; *cmap_new(c, id, 0) = copy; }
        send_noop(c);
        return;
    }
    case 81: case 82:   /* InstallColormap, UninstallColormap */
        send_noop(c);
        return;
    case 84: {  /* AllocColor */
        cmap_t *m = cmap_of(c, r32(c, q + 4));
        int px = alloc_ro(c, m, r16(c, q + 8), r16(c, q + 10), r16(c, q + 12));
        pend_t *p = pend_add(c, RP_LOCAL);
        local_reply(c, p, 0);
        w16(c, p->local + 8, m->c[px].r); w16(c, p->local + 10, m->c[px].g); w16(c, p->local + 12, m->c[px].b);
        w32(c, p->local + 16, px);
        send_placeholder(c);
        return;
    }
    case 85: {  /* AllocNamedColor: the server looks the name up, the proxy allocates */
        if (12 + (size_t)r16(c, q + 8) > len) break;
        pend_t *p = pend_add(c, RP_ALLOCNAMED);
        p->cmap = r32(c, q + 4);
        q[0] = 92;   /* LookupColor has the same layout */
        w32(c, q + 4, c->defcmap);
        break;
    }
    case 86: {  /* AllocColorCells */
        cmap_t *m = cmap_of(c, r32(c, q + 4));
        int want = r16(c, q + 8), nplanes = r16(c, q + 10), got[256], n = 0;
        for (int i = 255; i >= 0 && n < want; i--)
            if (!m->c[i].used) got[n++] = i;
        if (nplanes > 0 || n < want) {   /* (plane groups are not modelled) */
            local_error(c, BadAlloc, op);
            return;
        }
        for (int i = 0; i < n; i++) m->c[got[i]] = (cell_t){0, 0, 0, 1, 1, 1};
        cmap_changed(c, m);
        pend_t *p = pend_add(c, RP_LOCAL);
        local_reply(c, p, n);
        w16(c, p->local + 8, n);
        for (int i = 0; i < n; i++) w32(c, p->local + 32 + 4 * i, got[i]);
        send_placeholder(c);
        return;
    }
    case 87:    /* AllocColorPlanes: not modelled */
        local_error(c, BadAlloc, op);
        return;
    case 88: {  /* FreeColors */
        cmap_t *m = cmap_of(c, r32(c, q + 4));
        for (size_t o = 12; o + 4 <= len; o += 4) {
            uint32_t px = r32(c, q + o) & 255;
            if (m == c->def && px < 2) continue;   /* white and black stay */
            if (m->c[px].refs && --m->c[px].refs == 0) m->c[px].used = 0;
        }
        send_noop(c);
        return;
    }
    case 89: {  /* StoreColors */
        cmap_t *m = cmap_of(c, r32(c, q + 4));
        for (size_t o = 8; o + 12 <= len; o += 12) {
            cell_t *e = &m->c[r32(c, q + o) & 255];
            if (q[o + 10] & DoRed) e->r = r16(c, q + o + 4);
            if (q[o + 10] & DoGreen) e->g = r16(c, q + o + 6);
            if (q[o + 10] & DoBlue) e->b = r16(c, q + o + 8);
            e->used = 1;
        }
        cmap_changed(c, m);
        send_noop(c);
        return;
    }
    case 90: {  /* StoreNamedColor: a LookupColor upstream, whose reply the proxy keeps.
                   (The cell changes when that reply arrives, so a request that follows
                   at once may still see the old colour.) */
        size_t nl = r16(c, q + 12), n = 12 + ((nl + 3) & ~(size_t)3);
        if (16 + nl > len) break;
        pend_t *p = pend_add(c, RP_STORENAMED);
        p->cmap = r32(c, q + 4); p->pixel = r32(c, q + 8); p->flags = q[1];
        uint8_t *o = xalloc(n);
        o[0] = 92;
        w16(c, o + 2, n / 4);
        w32(c, o + 4, c->defcmap);
        w16(c, o + 8, nl);
        memcpy(o + 12, q + 16, nl);
        send_request(c, o, n, 0);
        free(o);
        return;
    }
    case 91: {  /* QueryColors */
        cmap_t *m = cmap_of(c, r32(c, q + 4));
        size_t n = (len - 8) / 4;
        pend_t *p = pend_add(c, RP_LOCAL);
        local_reply(c, p, n * 2);
        w16(c, p->local + 8, n);
        for (size_t i = 0; i < n; i++) {
            const cell_t *e = &m->c[r32(c, q + 8 + 4 * i) & 255];
            uint8_t *d = p->local + 32 + 8 * i;
            w16(c, d, e->r); w16(c, d + 2, e->g); w16(c, d + 4, e->b);
        }
        send_placeholder(c);
        return;
    }
    case 92:    /* LookupColor */
        if (map_get(&c->cmaps, r32(c, q + 4))) w32(c, q + 4, c->defcmap);
        break;
    case 98: {  /* QueryExtension */
        size_t nl = r16(c, q + 4);
        if (8 + nl > len) break;
        pend_add(c, RP_QUERYEXT)->flags = hidden_extension(q + 8, nl) |
            ((nl == 7 && !memcmp(q + 8, "MIT-SHM", 7)) << 1);
        break;
    }
    }
    send_request(c, q, len, 0);
    if (refocus) quartz_set_focus(c, refocus);
}

/* ------------------------------------------------------------------ replies, errors, events */
static void handle_server_packet(conn_t *c, uint8_t *r, size_t len)
{
    int type = r[0] & 0x7f;
    if (r[0] > 1 && type == KeymapNotify) {   /* the one event without a sequence number */
        bput(&c->cout, r, len);
        return;
    }
    uint16_t useq = r16(c, r + 2), seq = c->seqmap[useq];
    w16(c, r + 2, seq);

    if (r[0] == 0) {   /* error */
        int own = c->own[useq];
        if (trace) tracef("error %u seq %u major %u value %#x%s", r[1], seq, r[10], r32(c, r + 4), own ? " (the proxy's request: dropped)" : "");
        if (own) return;
        pend_t *p = pend_take(c, seq);
        if (p && p->kind == RP_ALLOCNAMED) r[10] = 85;   /* (sent as LookupColor) */
        if (p && p->kind == RP_STORENAMED) r[10] = 90;
        bput(&c->cout, r, len);
        pend_free(p);
        return;
    }
    if (r[0] != 1) {   /* event */
        if (trace) {
            if (type == ButtonPress || type == ButtonRelease)
                tracef("event %u%s seq %u time %#x root %#x evwin %#x child %#x", type, (r[0] & 0x80) ? " (sent)" : "",
                       seq, r32(c, r + 4), r32(c, r + 8), r32(c, r + 12), r32(c, r + 16));
            else
                tracef("event %u%s seq %u win %#x %#x", type, (r[0] & 0x80) ? " (sent)" : "", seq, r32(c, r + 4), r32(c, r + 8));
        }
        if (type == FocusIn) quartz_focus_in(c, r32(c, r + 4));
        bput(&c->cout, r, len);
        return;
    }
    if (trace) tracef("reply seq %u len %zu", seq, len);
    pend_t *p = pend_take(c, seq);
    if (!p) { bput(&c->cout, r, len); return; }
    switch (p->kind) {
    case RP_LOCAL:   /* the proxy's answer (a reply or an error) instead of the placeholder's */
        w16(c, p->local + 2, seq);
        bput(&c->cout, p->local, p->nlocal);
        break;
    case RP_GEOMETRY:
        if (r[1] != 1) r[1] = 8;   /* depth */
        bput(&c->cout, r, len);
        break;
    case RP_GETIMAGE:
        getimage_reply(c, p, r, len);
        break;
    case RP_BITREV:   /* bitmap data, in the server's bit order */
        bitrev(r + 32, len - 32);
        bput(&c->cout, r, len);
        break;
    case RP_QUERYEXT:
        if (p->flags & 1) memset(r + 8, 0, 4);   /* present, major opcode, first event, first error */
        else if ((p->flags & 2) && r[8]) { c->shmop = r[9]; c->shmerr = r[11]; }
        bput(&c->cout, r, len);
        break;
    case RP_ALLOCNAMED: {   /* LookupColor's reply: the exact colour at 8, the screen's at 14 */
        cmap_t *m = cmap_of(c, p->cmap);
        uint16_t er = r16(c, r + 8), eg = r16(c, r + 10), eb = r16(c, r + 12);
        int px = alloc_ro(c, m, er, eg, eb);
        uint8_t o[32] = {1};
        w16(c, o + 2, seq);
        w32(c, o + 8, px);
        w16(c, o + 12, er); w16(c, o + 14, eg); w16(c, o + 16, eb);
        w16(c, o + 18, m->c[px].r); w16(c, o + 20, m->c[px].g); w16(c, o + 22, m->c[px].b);
        bput(&c->cout, o, 32);
        break;
    }
    case RP_STORENAMED: {   /* (StoreNamedColor has no reply) */
        cmap_t *m = cmap_of(c, p->cmap);
        cell_t *e = &m->c[p->pixel & 255];
        if (p->flags & DoRed) e->r = r16(c, r + 8);
        if (p->flags & DoGreen) e->g = r16(c, r + 10);
        if (p->flags & DoBlue) e->b = r16(c, r + 12);
        e->used = 1;
        cmap_changed(c, m);
        break;
    }
    }
    pend_free(p);
}

/* ------------------------------------------------------------------ connection setup */
/* The server's answer to the connection setup -> the 8-bit screen.  0: this server cannot
   be proxied (the message makes no sense, or its root visual has no colour masks). */
static int rewrite_setup(conn_t *c, uint8_t *s, size_t len)
{
    if (s[0] != 1) {   /* refused: the client is told why */
        bput(&c->cout, s, len);
        return 1;
    }
    if (len < 40) return 0;
    size_t vlen = r16(c, s + 24);
    c->smaxreq = r16(c, s + 26);
    int nscreens = s[28], nformats = s[29];
    c->img_msb = s[30] == MSBFirst;
    c->bits_lsb = s[31] == LSBFirst;
    c->bpad = s[33];
    size_t fmts = 40 + ((vlen + 3) & ~(size_t)3);
    size_t scr = fmts + 8 * (size_t)nformats;
    if (!nscreens || scr + 40 > len) return 0;
    if (c->bpad != 8 && c->bpad != 16 && c->bpad != 32) return 0;

    c->rootwin = r32(c, s + scr);
    c->defcmap = r32(c, s + scr + 4);
    c->rootvis = r32(c, s + scr + 32);
    c->sdepth = s[scr + 38];
    int ndepths = s[scr + 39], vclass = -1;
    for (int i = 0; i < nformats; i++)
        if (s[fmts + 8 * i] == c->sdepth) { c->sbpp = s[fmts + 8 * i + 1]; c->spad = s[fmts + 8 * i + 2]; }
    size_t d = scr + 40;
    for (int i = 0; i < ndepths; i++) {
        if (d + 8 > len) return 0;
        size_t nv = r16(c, s + d + 2);
        if (d + 8 + 24 * nv > len) return 0;
        for (size_t v = 0; v < nv; v++) {
            const uint8_t *vis = s + d + 8 + 24 * v;
            if (r32(c, vis) != c->rootvis) continue;
            vclass = vis[4];
            c->rmask = r32(c, vis + 8); c->gmask = r32(c, vis + 12); c->bmask = r32(c, vis + 16);
        }
        d += 8 + 24 * nv;
    }
    if ((vclass != TrueColor && vclass != DirectColor) || !c->rmask || !c->gmask || !c->bmask) {
        warn("the root visual of %s is not TrueColor (class %d): nothing to translate to", upstream, vclass);
        return 0;
    }
    if ((c->sbpp != 8 && c->sbpp != 16 && c->sbpp != 24 && c->sbpp != 32) || (c->spad != 8 && c->spad != 16 && c->spad != 32)) {
        warn("%s has images of %d bits per pixel, pad %d, for depth %d: not supported", upstream, c->sbpp, c->spad, c->sdepth);
        return 0;
    }

    /* Bitmaps: GlobalView builds its 1-bit images (cursors, icons, stipples) in Sun's
       order, most significant bit first, whatever the server says.  The image byte order
       is presented most significant first as well when the server's two orders agree:
       GlobalView's X library swaps the 16-bit words of some bitmaps (the text caret) to
       the byte order it is shown, and with both orders MSBFirst 1-bit data is one plain
       stream of bytes, which per-byte bit reversal turns into what an LSBFirst/LSBFirst
       server wants.  (8-bit pixels, all the client sees otherwise, have no byte order.)
       A server with mixed orders keeps its byte order. */
    if (c->bits_lsb == !c->img_msb) s[30] = MSBFirst;
    s[31] = MSBFirst;

    /* the new message: the same header and vendor, formats for depths 1 and 8, one screen */
    buf_t o = {0};
    bput(&o, s, fmts);
    uint8_t f[16] = {1, 1, (uint8_t)c->bpad, 0, 0, 0, 0, 0, 8, 8, 32};
    for (int i = 0; i < nformats; i++)
        if (s[fmts + 8 * i] == 1) memcpy(f, s + fmts + 8 * i, 8);
    bput(&o, f, sizeof f);
    uint8_t *h = bdata(&o);
    h[28] = 1;   /* screens */
    h[29] = 2;   /* formats */
    uint32_t maxreq = 0xfff0 / (c->sbpp / 8);   /* 8-bit image data grows by that factor */
    if (maxreq > c->smaxreq) maxreq = c->smaxreq;
    w16(c, h + 26, maxreq);

    uint8_t ns[40];
    memcpy(ns, s + scr, 40);
    w32(c, ns + 8, 0);     /* white pixel */
    w32(c, ns + 12, 1);    /* black pixel */
    w16(c, ns + 28, 1); w16(c, ns + 30, 1);   /* installed maps: one */
    if (geom_w && geom_h) {   /* -geometry: a smaller screen, the millimetres in proportion */
        unsigned w0 = r16(c, ns + 20), h0 = r16(c, ns + 22);
        if (geom_w < w0) { w16(c, ns + 24, r16(c, ns + 24) * geom_w / w0); w16(c, ns + 20, geom_w); }
        if (geom_h < h0) { w16(c, ns + 26, r16(c, ns + 26) * geom_h / h0); w16(c, ns + 22, geom_h); }
    }
    ns[38] = 8;            /* root depth */
    ns[39] = 2;            /* depths: 1 (no visuals) and 8 */
    bput(&o, ns, 40);
    uint8_t d1[8] = {1};
    bput(&o, d1, 8);
    uint8_t d8[8 + 24] = {8};
    w16(c, d8 + 2, 1);     /* one visual */
    w32(c, d8 + 8, c->rootvis);
    d8[12] = PseudoColor;
    d8[13] = 8;            /* bits per rgb value */
    w16(c, d8 + 14, 256);  /* colormap entries */
    bput(&o, d8, sizeof d8);
    w16(c, bdata(&o) + 6, (o.n - 8) / 4);
    bput(&c->cout, bdata(&o), o.n);
    free(o.p);

    /* the default colormap, with Sun's assignment */
    c->def = xalloc(sizeof *c->def);
    c->def->c[0] = (cell_t){0xffff, 0xffff, 0xffff, 1, 0, 1};
    c->def->c[1] = (cell_t){0, 0, 0, 1, 0, 1};
    map_set(&c->cmaps, c->defcmap, c->def);
    c->state = ST_RUN;
    info("server depth %d, %d bits per pixel, masks %x/%x/%x, root visual %#x, default colormap %#x",
         c->sdepth, c->sbpp, c->rmask, c->gmask, c->bmask, c->rootvis, c->defcmap);
    return 1;
}

static void nonblocking(int fd)
{
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
}

/* Connect to the real display and send it the client's setup request, with the
   authorisation for that display instead of the client's.  0: no connection. */
static int start_upstream(conn_t *c, const uint8_t *setup)
{
    const char *colon = strrchr(upstream, ':');
    int num = atoi(colon + 1);
    char host[256], local[256] = "", numstr[16];
    snprintf(host, sizeof host, "%.*s", (int)(colon - upstream), upstream);
    snprintf(numstr, sizeof numstr, "%d", num);
    gethostname(local, sizeof local - 1);
    const char *auth_addr = local;
    int family = FamilyLocal, fd = -1;
    if (!host[0] || !strcmp(host, "unix") || host[0] == '/') {
        struct sockaddr_un sa = {.sun_family = AF_UNIX};
        /* a path is XQuartz's launchd socket, "/private/tmp/com.apple.launchd.X/org.xquartz:0" */
        if (host[0] == '/') snprintf(sa.sun_path, sizeof sa.sun_path, "%s", upstream);
        else snprintf(sa.sun_path, sizeof sa.sun_path, GVX_HOST_X11_DIR "/X%d", num);
        fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0 || connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
            warn("cannot connect to %s: %s", upstream, strerror(errno));
            if (fd >= 0) close(fd);
            return 0;
        }
    } else {
        struct addrinfo hints = {.ai_socktype = SOCK_STREAM}, *list = NULL, *ai;
        char port[16];
        snprintf(port, sizeof port, "%d", 6000 + num);
        if (getaddrinfo(host, port, &hints, &list)) { warn("cannot resolve %s", host); return 0; }
        for (ai = list; ai; ai = ai->ai_next) {
            fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
            if (fd >= 0 && connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
            if (fd >= 0) close(fd);
            fd = -1;
        }
        freeaddrinfo(list);
        if (fd < 0) { warn("cannot connect to %s: %s", upstream, strerror(errno)); return 0; }
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        family = FamilyInternet;
        auth_addr = host;
    }
    nonblocking(fd);
    c->sfd = fd;

    Xauth *xa = XauGetBestAuthByAddr(family, strlen(auth_addr), auth_addr, strlen(numstr), numstr, 0, NULL, NULL);
    if (!xa && family == FamilyInternet)
        xa = XauGetBestAuthByAddr(FamilyLocal, strlen(local), local, strlen(numstr), numstr, 0, NULL, NULL);
    size_t nl = xa ? xa->name_length : 0, dl = xa ? xa->data_length : 0;
    static const uint8_t pad[4];
    uint8_t h[12];
    memcpy(h, setup, 12);
    w16(c, h + 6, nl); w16(c, h + 8, dl);
    bput(&c->sout, h, 12);
    if (nl) bput(&c->sout, xa->name, nl);
    bput(&c->sout, pad, -nl & 3);
    if (dl) bput(&c->sout, xa->data, dl);
    bput(&c->sout, pad, -dl & 3);
    if (xa) XauDisposeAuth(xa);
    return 1;
}

/* ------------------------------------------------------------------ the two streams */
/* Each returns 0 when the connection has to be closed. */
static int process_client(conn_t *c)
{
    for (;;) {
        uint8_t *p = bdata(&c->cin);
        size_t n = c->cin.n;
        if (c->state == ST_NEW) {
            if (n < 12) return 1;
            if (p[0] != 'B' && p[0] != 'l') return 0;
            c->msb = p[0] == 'B';
            size_t need = 12 + ((r16(c, p + 6) + 3) & ~3u) + ((r16(c, p + 8) + 3) & ~3u);
            if (n < need) return 1;
            if (!start_upstream(c, p)) return 0;
            bdrop(&c->cin, need);
            c->state = ST_SETUP;
            continue;
        }
        if (c->state == ST_SETUP) return 1;   /* requests wait until the server is known */
        if (n < 4) return 1;
        size_t len = (size_t)r16(c, p + 2) * 4;
        if (!len) {   /* a BIG-REQUESTS length, though the extension is hidden */
            warn("a client sent a request with length 0: closing its connection");
            return 0;
        }
        if (n < len) return 1;
        handle_request(c, p, len);
        bdrop(&c->cin, len);
    }
}
static int process_server(conn_t *c)
{
    for (;;) {
        uint8_t *p = bdata(&c->sin);
        size_t n = c->sin.n;
        if (c->state != ST_RUN) {
            if (n < 8) return 1;
            size_t need = 8 + (size_t)r16(c, p + 6) * 4;
            if (n < need) return 1;
            if (!rewrite_setup(c, p, need)) return 0;
            bdrop(&c->sin, need);
            continue;   /* (a refused setup: the server closes the connection next) */
        }
        if (n < 32) return 1;
        size_t len = 32;
        if (p[0] == 1 || (p[0] & 0x7f) == GenericEvent) len += (size_t)r32(c, p + 4) * 4;
        if (n < len) return 1;
        handle_server_packet(c, p, len);
        bdrop(&c->sin, len);
    }
}

/* read what there is; 0: end of file or an error */
static int fill(int fd, buf_t *b)
{
    for (int i = 0; i < 16; i++) {
        ssize_t k = read(fd, breserve(b, 65536), 65536);
        if (k > 0) { b->n += k; if (k < 65536) return 1; continue; }
        if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return 1;
        return 0;
    }
    return 1;
}
/* write what can be written; 0: an error */
static int drain(int fd, buf_t *b)
{
    while (b->n) {
        ssize_t k = write(fd, bdata(b), b->n);
        if (k < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
        bdrop(b, k);
    }
    return 1;
}

static void map_free(map_t *m, int records)
{
    for (uint32_t i = 0; records && i < m->cap; i++)
        if (m->s[i].v && m->s[i].v != TOMB) free(m->s[i].v);
    free(m->s);
}
static void conn_free(conn_t *c)
{
    if (grabber == c) grabber = NULL;
    close(c->cfd);
    if (c->sfd >= 0) close(c->sfd);
    while (c->pend) { pend_t *p = c->pend; c->pend = p->next; pend_free(p); }
    for (uint32_t i = 0; i < c->shmpix.cap; i++)
        if (c->shmpix.s[i].v && c->shmpix.s[i].v != TOMB) shmpix_release(c, c->shmpix.s[i].v);
    for (uint32_t i = 0; i < c->shms.cap; i++)
        if (c->shms.s[i].v && c->shms.s[i].v != TOMB) {
            shmseg_t *sm = c->shms.s[i].v;
            shmseg_unmap(sm);
            free(sm);
        }
    map_free(&c->cmaps, 1); map_free(&c->gcs, 1); map_free(&c->wins, 1); map_free(&c->pixmaps, 0);
    map_free(&c->shms, 0); map_free(&c->shmpix, 0);
    free(c->cin.p); free(c->sin.p); free(c->cout.p); free(c->sout.p);
    free(c);
    info("client gone");
}

/* ------------------------------------------------------------------ the display socket */
static char sockpath[108];   /* removed when the proxy stops */
static void on_term(int sig)
{
    if (sockpath[0]) unlink(sockpath);
    signal(sig, SIG_DFL);
    raise(sig);
}
/* a socket file that nobody accepts connections on: left by a proxy that died */
static int stale_socket(const char *path)
{
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0) return 0;
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    snprintf(a.sun_path, sizeof a.sun_path, "%s", path);
    int r = connect(s, (struct sockaddr *)&a, sizeof a), e = errno;
    close(s);
    return r < 0 && (e == ECONNREFUSED || e == ENOENT);
}
/* listen on display num, or on the first free one from 20; the display number is stored */
static int listen_display(int *num)
{
    int lfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (lfd < 0) die("socket: %s", strerror(errno));
    mkdir(GVX_HOST_X11_DIR, 01777);
    struct sockaddr_un sa = {.sun_family = AF_UNIX};
    int fixed = *num >= 0, n;
    for (n = fixed ? *num : 20; n < 100; n++) {
        char lock[64];
        snprintf(sa.sun_path, sizeof sa.sun_path, GVX_HOST_X11_DIR "/X%d", n);
        snprintf(lock, sizeof lock, GVX_HOST_X11_LOCK, n);
        /* in use: a lock file (an X server) or a socket that someone listens on */
        if (!fixed && (access(lock, F_OK) == 0 || (access(sa.sun_path, F_OK) == 0 && !stale_socket(sa.sun_path)))) continue;
        unlink(sa.sun_path);
        if (bind(lfd, (struct sockaddr *)&sa, sizeof sa) == 0) break;
        if (fixed) die("cannot listen on %s: %s", sa.sun_path, strerror(errno));
    }
    if (n == 100) die("no free display number between :20 and :99");
    chmod(sa.sun_path, 0777);   /* like an X server: any local user may connect */
    snprintf(sockpath, sizeof sockpath, "%s", sa.sun_path);
    if (listen(lfd, 16) < 0) die("listen: %s", strerror(errno));
    nonblocking(lfd);
    *num = n;
    return lfd;
}

#define HIGH_WATER (8u << 20)   /* stop reading one side while this much waits for the other */

int main(int argc, char **argv)
{
    int num = -1, idle_exit = 300;
    upstream = getenv("DISPLAY");
    trace = getenv("X8PROXY_TRACE") != NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-display") && i + 1 < argc) upstream = argv[++i];
        else if (!strcmp(argv[i], "-n") && i + 1 < argc) num = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "-idle") && i + 1 < argc) idle_exit = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-geometry") && i + 1 < argc && sscanf(argv[i + 1], "%ux%u", &geom_w, &geom_h) == 2) i++;
        else die("usage: x8proxy [-display host:N] [-n N] [-idle SECONDS] [-geometry WxH] [-v]");
    }
    if (!upstream) die("no display: set DISPLAY or give -display");
    if (!strrchr(upstream, ':')) die("bad display name %s", upstream);
    quartz_init();
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_term); signal(SIGINT, on_term); signal(SIGHUP, on_term);
    int lfd = listen_display(&num);
    printf(":%d\n", num);
    fflush(stdout);
    info("display :%d -> %s", num, upstream);

    conn_t **conns = NULL;
    struct pollfd *pf = NULL;
    int nconns = 0, cap = 0, served = 0;
    for (;;) {
        if (nconns + 1 > cap) {
            cap = nconns * 2 + 8;
            conns = realloc(conns, cap * sizeof *conns);
            pf = realloc(pf, (1 + 2 * (size_t)cap) * sizeof *pf);
            if (!conns || !pf) die("out of memory");
        }
        /* GlobalView has quit: when a client has been served and none is left for
           idle_exit seconds, the proxy goes too */
        int timeout = (served && !nconns && idle_exit > 0) ? idle_exit * 1000 : -1;
        uint64_t now = now_ms();
        pf[0] = (struct pollfd){lfd, POLLIN, 0};
        for (int i = 0; i < nconns; i++) {
            conn_t *c = conns[i];
            pf[1 + 2 * i] = (struct pollfd){c->cfd, (c->sout.n < HIGH_WATER ? POLLIN : 0) | (c->cout.n ? POLLOUT : 0), 0};
            pf[2 + 2 * i] = (struct pollfd){c->sfd, (c->cout.n < HIGH_WATER ? POLLIN : 0) | (c->sout.n ? POLLOUT : 0), 0};
            if (c->raise_win) {
                int wait = c->raise_due_ms <= now ? 0 : (int)(c->raise_due_ms - now);
                if (timeout < 0 || wait < timeout) timeout = wait;
            }
        }
        int polled = nconns;
        int pr = poll(pf, 1 + 2 * polled, timeout);
        if (pr < 0) {
            if (errno == EINTR) continue;
            die("poll: %s", strerror(errno));
        }
        if (pr == 0 && served && !nconns) {
            info("no clients for %d s: exiting", idle_exit);
            unlink(sockpath);
            return 0;
        }
        if (pf[0].revents & POLLIN) {
            int fd = accept(lfd, NULL, NULL);
            if (fd >= 0) {
                nonblocking(fd);
                conn_t *c = xalloc(sizeof *c);
                c->cfd = fd; c->sfd = -1;
                c->primary = 1;
                c->pendtail = &c->pend;
                conns[nconns++] = c;
                served = 1;
                info("client connected");
            }
        }
        now = now_ms();
        for (int i = 0; i < polled; i++) {
            conn_t *c = conns[i];
            int ok = 1, client_eof = 0, server_eof = 0;
            if (pf[1 + 2 * i].revents & (POLLIN | POLLHUP | POLLERR)) client_eof = !fill(c->cfd, &c->cin);
            if (c->sfd >= 0 && (pf[2 + 2 * i].revents & (POLLIN | POLLHUP | POLLERR))) server_eof = !fill(c->sfd, &c->sin);
            /* the server first: its setup answer lets the client's requests through */
            if (c->sfd >= 0) ok = process_server(c);
            if (ok && !client_eof) ok = process_client(c);
            if (ok && c->state == ST_RUN && c->raise_win && c->raise_due_ms <= now) quartz_raise_due(c);
            if (c->sfd >= 0 && !drain(c->sfd, &c->sout)) ok = 0;
            if (!drain(c->cfd, &c->cout)) ok = 0;   /* (also the last words of a server that is gone) */
            c->dead = !ok || client_eof || server_eof;
        }
        int kept = 0;
        for (int i = 0; i < nconns; i++) {
            if (conns[i]->dead) conn_free(conns[i]);
            else conns[kept++] = conns[i];
        }
        nconns = kept;
    }
}
