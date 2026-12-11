/* nethub_frame.h - a frame for a NetHub (nethub/nethub.c): a 2-byte big-endian length, then
 * the Ethernet frame, padded to the Ethernet minimum of 60 bytes.  Frames longer than the
 * hub's max_frame (the [nethub] setting, 64 to 1514) are not sent.  Used by xnskernel's
 * nethub backend; tested in tests/unit/test_nethub.c. */
#ifndef GVX_NETHUB_FRAME_H
#define GVX_NETHUB_FRAME_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* encode the n-byte frame f into out (room for 2 + 1514 bytes): the bytes to send, or 0 when
   the frame is longer than max_frame (or 1514) and must not be sent */
static inline size_t nethub_encode(uint8_t *out, const uint8_t *f, size_t n, int max_frame)
{
    if (n > (size_t)max_frame || n > 1514) return 0;
    memcpy(out + 2, f, n);
    if (n < 60) { memset(out + 2 + n, 0, 60 - n); n = 60; }
    out[0] = (uint8_t)(n >> 8);
    out[1] = (uint8_t)n;
    return n + 2;
}
#endif
