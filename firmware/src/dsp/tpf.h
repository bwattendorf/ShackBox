/* RTTY's twin peak filter (tpf.c), ShackBox's: MULTI > TPF in RTTY. Two
   resonators, one on the mark tone and one on the space tone, summed: the
   two tones pass as they were and the noise round and between them is
   cut. Written from the textbook resonator (a two-pole band-pass of 0 dB
   at its centre), nothing copied.

   The ARM's word (rxopt.h, ShackBox's receive options):

     5D 02 vv vv   bit 15: on; bits 11..0: the shift, Hz (170, 200, 425,
                   850 from the RTTY page's SHIFT)

   The mark is the 11 word's (the BFO, 2125 Hz); the space is the mark +
   the shift in RTTY (the lower sideband: the space, lower on air, is
   higher in the audio) and the mark - the shift in RTTY-R. Only in those
   two modes and only while receiving (main.c). Receive only. */

#ifndef TPF_H
#define TPF_H

#define TPF_BW 80.0f            /* each peak's width, Hz (-3 dB) */

extern int tpf_on;              /* the word's bit 15 */

/* the 5D 02 word's value (rxopt.c) */
void tpf_word(int v);
/* one audio sample of an RTTY machine (@mode RX_RTTY or RX_RTTYR, its
   mark @mark Hz) in, one out */
float tpf_frame(float a, int mode, float mark);

#endif
