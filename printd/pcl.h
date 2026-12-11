/*
 * pcl.h - the PCL 5 that GlobalView's Local Printing sends to an HP LaserJet, rendered as
 * 1-bit pages at 300 dpi, and those pages written as a PDF.
 *
 * Local Printing formats a document with the Interpress printer fonts installed in the
 * Local Printer icon and drives the printer directly: for a LaserJet it downloads bitmap
 * soft fonts and prints text with them, and sends graphics as raster blocks.  The
 * interpreter covers what such a driver uses:
 *
 *   ESC E, ESC &l#A (page size), ESC &l#O (orientation), ESC &l#H (0 ejects), ESC &a#G
 *   (duplex side: a new page), ESC &l#E (top margin), ESC &u#D / ESC *t#R (resolution),
 *   ESC *p#X/#Y, ESC &a#H/#V/#C/#R (cursor), ESC *r#A/B/C/S, ESC *b#M (compression 0, 1,
 *   2, 3, 9), ESC *b#W / #V (row), ESC *b#Y, ESC *c#A/B/H/V/G/P (rectangles: rules, fills,
 *   shades), ESC *c#D / #E, ESC )s#W (soft font header) / ESC (s#W (bitmap character),
 *   ESC (#X / ESC )#X (font by id), SO/SI, CR, LF, FF, BS, HT, printable characters,
 *   ESC &k#H (HMI), ESC &l#C (VMI), ESC &l#D (lines per inch).
 * Other escape sequences are parsed and skipped.
 *
 * The PDF has one image per page (DeviceGray, 1 bit, RunLengthDecode) at the paper size
 * the job selected, or at a paper size given for all pages.
 */
#ifndef GVX_PCL_H
#define GVX_PCL_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

struct pcl_page {
    int w, h, stride;       /* pixels (1/300 inch), bytes per row */
    uint8_t *bits;          /* 1 = black, most significant bit first */
    int marked;             /* anything drawn */
    int paper, orient;      /* PCL page size code and orientation when it was ejected */
};

struct pcl_doc {
    struct pcl_page *pages;
    int npages, cap;
};

/* Render the PCL in D into DOC (pages appended).  PAPER is the page size code a job
   starts with (2: letter).  A job that marks nothing gets one blank page.  0, or -1 when
   out of memory. */
int pcl_render(const uint8_t *d, size_t n, int paper, struct pcl_doc *doc);
void pcl_free(struct pcl_doc *doc);

/* the PCL page size code of a paper name (letter, a4, legal, ...), or -1 */
int pcl_paper_code(const char *name);
/* the name of a page size code (an unknown code is letter) */
const char *pcl_paper_name(int code);
/* its size in 1/300 inch */
void pcl_paper_size(int code, int *w, int *h);

/* The PDF of DOC; FORCE_PAPER (a paper name or NULL) sets every page's size.  0, or -1
   (write error or out of memory). */
int pcl_write_pdf(const struct pcl_doc *doc, const char *force_paper, FILE *out);

/* PDF RunLengthDecode encoding of N bytes, each inverted (PDF DeviceGray: 1 is white);
   OUT needs pcl_rle_bound(n) bytes.  Returns the encoded length (ends with EOD, 128). */
size_t pcl_rle_bound(size_t n);
size_t pcl_rle_inverted(const uint8_t *in, size_t n, uint8_t *out);
#endif
