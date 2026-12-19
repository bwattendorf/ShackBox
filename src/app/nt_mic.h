/* Network Terminal mode's microphone (nt_mic.c): the DSP's probe (48 kHz,
 * radio.h radio_src_stream) down to the vocoders' 8 kHz, and the 8 kHz
 * audio through the network's own encoder into voice frames. No OS:
 * app/nt.c runs the first in the radio task (integers only) and the
 * second in the voc task (the encoders, floating point); the host tests
 * run both (tests/test_nt_mic.c). docs/NET_TERMINAL.md. */
#ifndef NT_MIC_H
#define NT_MIC_H

#include <stdint.h>
#include "ambe.h"
#include "c2enc.h"

/* ------------------------------------------------------------ 48 -> 8 kHz
 * A 36-tap low-pass (3.4 kHz, Hamming window; -6 dB at 3.4 kHz, -27 at
 * 5 kHz, -67 from 6 kHz), worked out only for each 6th sample, then the
 * gain (Q8: 256 is 1) with saturation. */
#define NT_FIR_N    36
#define NT_DECIM    6
#define NT_MIC_GAIN 256                 /* the probe's level into the encoders: bench check 4 */

struct nt_dec {
    int16_t h[NT_FIR_N];                /* the last samples, a ring */
    int at, k;
};
void nt_dec_init(struct nt_dec *d);
/* a 48 kHz sample in; 1 and *@out an 8 kHz sample each 6th, else 0 */
int nt_dec_put(struct nt_dec *d, int16_t s, int16_t *out);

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
