/* The transmit monitor (mon.c), ShackBox's: MULTI > MONITOR. While
   transmitting, the transmit audio's source (the microphone, the USB
   codec or the ARM's sound, as MIC GAIN sets it: before tx.c's compressor
   and filter) into the headphones, at the monitor's level and the AF
   gain.

   Receive side only: main.c reads the source as tx_frame() does
   (src_word(), a plain read) and adds the monitor to the speaker codec's
   two slots alone. Nothing goes to the transmitter, the USB codec (the
   PC, the Bluetooth headset) or the web page's audio. Only with
   headphones in (the 66 word): from the speaker the microphone would hear
   it, and that would reach the transmitter; but the ARM's own sound (FT8,
   the data modes; main.c) into the speaker too, the microphone being off
   the air then. Not in CW (its side tone is
   the monitor) nor in loopback.

   The ARM's word (rxopt.h, ShackBox's receive options):

     5D 03 vv vv   bit 15: on; bits 7..0: the level, 0..100 % */

#ifndef MON_H
#define MON_H

extern int mon_on;              /* the word's bit 15 */

/* the 5D 03 word's value (rxopt.c) */
void mon_word(int v);
/* the sample to add to the headphones' slots for the transmit source's
   sample @src (-1..1): 0 unless on, @transmitting, with @phones in, in a
   @mode other than CW and CW-R and not in @loopback */
float mon_frame(float src, int transmitting, int phones, int mode, int loopback);

#endif
