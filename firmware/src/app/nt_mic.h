/* Network Terminal mode's microphone (nt_mic.c): the DSP's probe (48 kHz,
 * radio.h radio_src_stream) down to the vocoders' 8 kHz. Integers only:
 * app/nt.c runs it in the radio task, which has no VFP (the encoders are
 * nt_enc.h's, in the voc task). No OS; tests/test_nt_mic.c.
 * docs/NET_TERMINAL.md. */
#ifndef NT_MIC_H
#define NT_MIC_H

#include <stdint.h>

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

#endif
