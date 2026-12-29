/* ShackBox's receive options (rxopt.c): the ARM's word 5D kk vv vv, one
   word number for every option, kk the option, vvvv its value. Stock's
   program has no 5D word, nor does upstream's (va3bpf/Open705, whose own
   numbers run down from 7F); tools/test_dsp_words.py checks that no other
   handler takes it. The ARM builds the words in drivers/rx_dsp.c.

     5D 01 00 0v   WFM's de-emphasis: v 0 75 us (the default), 1 50 us
     5D 02 vv vv   RTTY's twin peak filter: bit 15 on, bits 11..0 the
                   shift, Hz (tpf.h)
     5D 03 vv vv   the transmit monitor, to the headphones: bit 15 on,
                   bits 7..0 the level, 0..100 % (mon.h)
     5D 04 / 05 / 06 vv vv   the manual notch, the CW peak, bass and
                   treble, for listening (rxf.h)

   An option not known here is left alone. Receive only: nothing here
   reaches the transmitter (tx.c) or the words that key the radio. */

#ifndef RXOPT_H
#define RXOPT_H

#define RXOPT_WORD   0x5D       /* the word's number (top byte) */
#define RXOPT_DEEMPH 0x01       /* kk: WFM's de-emphasis */
#define RXOPT_TPF    0x02       /* kk: RTTY's twin peak filter (tpf.h) */
#define RXOPT_MON    0x03       /* kk: the transmit monitor (mon.h) */
#define RXOPT_NOTCH  0x04       /* kk: the manual notch (rxf.h) */
#define RXOPT_PEAK   0x05       /* kk: the CW peak (rxf.h) */
#define RXOPT_TONE   0x06       /* kk: bass and treble (rxf.h) */

void rxopt_word(int w);

#endif
