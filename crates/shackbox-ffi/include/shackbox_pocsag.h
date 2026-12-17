/* POCSAG paging receive for ShackBox (shackbox-modes, crates/pocsag and
 * crates/shackbox-ffi/src/pocsag_if.rs).
 *
 * Push FM discriminator samples (signed 16-bit, any scale, either
 * polarity; 24000 Hz suits 512, 1200 and 2400 bit/s) from a paging
 * channel (for example DAPNET's 439.9875 MHz in the 70 cm band). Batches
 * are found by their sync word in either polarity; BCH(31,21) puts right
 * up to two wrong bits a codeword; pages come out with the pager address
 * (RIC), function bits and text (function 0 read as numeric, 1-3 as
 * alphanumeric). Unlike 9600 baud packet this fits the radio's normal FM
 * path. Tested on synthetic samples only; never on a radio or a real
 * transmitter. RECEIVE ONLY. Listening to commercial paging is not
 * allowed everywhere; the docs must say so.
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_POCSAG_H
#define SHACKBOX_POCSAG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_POCSAG_TEXT 241

struct sbx_pocsag_msg {
    uint32_t ric;           /* pager address, 21 bits */
    int32_t function;       /* 0..3 */
    int32_t kind;           /* 0 tone only, 1 numeric, 2 alphanumeric */
    int32_t baud;           /* 512, 1200 or 2400 */
    int32_t bad_codewords;  /* codewords that could not be put right */
    int32_t fixed_bits;     /* bits put right */
    int32_t len;
    char text[SBX_POCSAG_TEXT];
};

struct sbx_pocsag_counts {
    uint32_t batches, codewords, bad_codewords, messages, dropped;
};

/* baud 512, 1200 or 2400, or 0 for all three. 0, or -1 if refused. */
int  sbx_pocsag_init(int rate_hz, int baud);
void sbx_pocsag_push(const int16_t *x, int n);
void sbx_pocsag_flush(void);   /* squelch closed: finish pages */
int  sbx_pocsag_read(struct sbx_pocsag_msg *out);   /* 1 read, 0 none */
void sbx_pocsag_counts(struct sbx_pocsag_counts *out);

#ifdef __cplusplus
}
#endif

#endif
