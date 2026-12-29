/* The listening filters (rxf.c), ShackBox's: the FILTER page's manual
   notch, CW peak, bass and treble (#145). Textbook biquads, our own code.

   They work on what is heard alone: the speaker, the headphones and the
   headset (main.c, after the ARM's, the PC's and the web page's audio has
   been taken), so a decoder never hears them. Receive only.

   The ARM's words (rxopt.h, ShackBox's receive options):

     5D 04 vv vv   the manual notch: bit 15 on, bits 13..12 the width (0
                   wide, 1 mid, 2 narrow), bits 11..0 its pitch, Hz. SSB,
                   DSB, ISB, CW, AM
     5D 05 vv vv   the CW peak: bit 15 on, bits 13..12 the width (0 320,
                   1 160, 2 80 Hz), at the CW pitch (the 11 word). CW, CW-R
     5D 06 bb tt   bass and treble, each a signed byte -5..+5, 2 dB a step:
                   shelves at 400 Hz and 1600 Hz. Every mode */

#ifndef RXF_H
#define RXF_H

#define RXF_LO 100              /* the notch's pitch, Hz */
#define RXF_HI 3500

void rxf_notch_word(int v);
void rxf_peak_word(int v);
void rxf_tone_word(int v);
/* is there anything to do in @mode (RX_...)? */
int rxf_busy(int mode);
/* one sample of what is heard, channel @ch (0 left and mono, 1 right, 2
   the headset in stereo), in @mode, the CW pitch @pitch Hz; one out */
float rxf_frame(float a, int ch, int mode, float pitch);

#endif
