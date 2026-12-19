/* SHA-256 (sha256.c), written from NIST FIPS 180-4 (2015), sections 4.1.2,
 * 4.2.2, 5.1.1, 5.3.3 and 6.2: the DMR Homebrew login's challenge answer
 * (hbp.h). Pure C, no tables but the standard's constants. */
#ifndef SHA256_H
#define SHA256_H

#include <stdint.h>

struct sha256 {
    uint32_t h[8];
    uint8_t block[64];
    uint32_t used;                      /* bytes in block */
    uint64_t bits;                      /* message length so far */
};

void sha256_init(struct sha256 *s);
void sha256_add(struct sha256 *s, const void *data, uint32_t n);
void sha256_end(struct sha256 *s, uint8_t out[32]);     /* also wipes the state */
void sha256(const void *data, uint32_t n, uint8_t out[32]);

#endif
