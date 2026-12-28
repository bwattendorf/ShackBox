/* Deflate unpacked as it comes (inflate.c): RFC 1951 in RFC 1950's wrapping
 * (zlib), written from the RFCs. For the online update's packed files
 * (upd_net.h). The input is asked for a byte at a time from @next; the
 * output is taken in pieces of any size. The sum at the end (Adler-32) is
 * not looked at: the update checks SHA-256 over what comes out.
 *
 * Any input is safe: a bad one ends in INF_BAD, never outside the struct.
 * No heap, no I/O. About 33 KB: from the heap, not a stack. */
#ifndef INFLATE_H
#define INFLATE_H

#include <stdint.h>

#define INF_WINDOW 32768u

enum { INF_BAD = -1, INF_INPUT = -2 };  /* not deflate; @next said -1 */

struct inf_codes {
    uint16_t count[16];                 /* codes of each length */
    uint16_t sym[288];                  /* the symbols in code order */
};

struct inflate {
    int (*next)(void *ctx);             /* the next input byte, or -1: none, for good */
    void *ctx;
    uint32_t bits;
    int nbits;
    int state, last, err;
    uint32_t len, dist;                 /* still to copy: a match, or a stored block's bytes */
    uint32_t at, total;                 /* the window's place, the bytes out so far */
    struct inf_codes lit, dst;
    uint8_t win[INF_WINDOW];
};

void inflate_init(struct inflate *z, int (*next)(void *ctx), void *ctx);
/* the next bytes out, @room at most: how many, 0 the end, or below 0, INF_*
 * (and the same again at every later call) */
int inflate_read(struct inflate *z, uint8_t *out, uint32_t room);

#endif
