/*
 * psfont.h - the Xerox Type 1 fonts in UNIX Printing's PostScript.
 *
 * GlobalView's UNIX Printing writes PostScript that names Xerox fonts (XeroxClassic-000,
 * XeroxModern-Bold-041, ...) that no host PostScript interpreter has; a printer without
 * them substitutes Courier and text loses its metrics.  The fonts are on the GlobalView
 * 2.1 CD (PostScriptPrinterFonts, installed in /opt/XSoft/GVX/psfonts), as .pfb files with
 * a font vendor's header before the PFB segments.  psfont_embed puts every one the job
 * uses into the job, as %%BeginResource sections after the header comments.
 */
#ifndef GVX_PSFONT_H
#define GVX_PSFONT_H
#include <stddef.h>
#include <stdint.h>

/* the /FontName in the first bytes of a font file: 0, or -1 (none) */
int psfont_name(const uint8_t *d, size_t n, char *name, size_t namelen);

/* the font as PostScript text (PFB segments decoded, the binary part in hex, 64 digits a
   line); a file that is already text is returned from its "%!".  malloc'd, length in *outn;
   NULL when out of memory */
uint8_t *psfont_pfa(const uint8_t *d, size_t n, size_t *outn);

/* the fonts there are: LOOKUP(ctx, name, &pfa, &len) gives a font as PostScript text
   (malloc'd, psfont_embed frees it) and returns 0, or returns -1 when there is no such font */
typedef int (*psfont_lookup)(void *ctx, const char *name, uint8_t **pfa, size_t *len);

/* PS with the fonts it uses and does not define embedded; malloc'd, length in *outn (NULL
   when out of memory).  The names embedded go to USED, comma separated ("" for none). */
uint8_t *psfont_embed(const uint8_t *ps, size_t n, psfont_lookup lookup, void *ctx, size_t *outn,
                      char *used, size_t usedlen);
#endif
