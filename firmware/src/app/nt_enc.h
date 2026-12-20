/* Network Terminal mode's encoder (nt_enc.c): the 8 kHz microphone
 * audio through the network's own encoder into voice frames. Floating
 * point: the voc task only (it has the VFP; built with the vocoders'
 * flags). No OS; tests/test_nt_mic.c. docs/NET_TERMINAL.md. */
#ifndef NT_ENC_H
#define NT_ENC_H

#include <stdint.h>
#include "ambe.h"
#include "c2enc.h"

/* ------------------------------------------------------------ the encoder
 * @codec hs_core.h HSC_AMBE2, HSC_DSTAR (@ae) or HSC_C2 (@ce): the state
 * lives where the caller has room (the voc task: dv_area, the RF modes'
 * area, unused while Terminal talks). */
struct nt_enc {
    int codec;
    ambe_encoder *ae;
    struct c2enc *ce;
    int n;                              /* samples in pcm */
    int flushed;                        /* AMBE: the look-ahead's frames pushed at the end */
    int16_t pcm[AMBE_N];
};
void nt_enc_start(struct nt_enc *e, int codec, ambe_encoder *ae, struct c2enc *ce);
/* an 8 kHz sample in; a frame's length (9, Codec 2 8) when one is ready
 * in @out, else 0 */
int nt_enc_put(struct nt_enc *e, int16_t s, uint8_t out[9]);
/* the talk's end: the samples left (padded with silence) and the
 * encoder's look-ahead, a frame a call: its length, 0 when all are out */
int nt_enc_flush(struct nt_enc *e, uint8_t out[9]);

#endif
