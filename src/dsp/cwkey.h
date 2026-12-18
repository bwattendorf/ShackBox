/* CW keying from the ARM (cwkey.c): the carrier on and off per element.

   The ARM's keyer (drivers/cw_key.c, shackbox-modes' sbx_cw_*, 1 ms a
   tick) runs ahead of the air by CW_KEY_LEAD_MS and sends its key line
   as runs, one 64 word a run (71 until upstream's twin PBT took it):

     64 0K dddd   a run: key down (K bit 16 = 1) or up, for dddd ms
                  (1..65535; 0 is ignored). Queued, played in order at
                  48 samples a ms, so the elements are as long as the
                  keyer made them, whenever the words came.
     64 C0 0000   the gate ON: in CW and CW-R the key is these runs (keyer.c, as a straight key) only while a
                  run with the key down plays; the queue emptied, the
                  key up. Sent before the transmit bit goes on.
     64 80 0000   the gate OFF: the queue emptied; CW is a steady carrier
                  again while the transmit bit is on (as before: the PTT,
                  "tx on"). Sent after the transmit bit is off.

   With the gate on, an empty queue is key UP: an ARM that stops sending
   drops the carrier within the lead (counted as an underrun when it cut
   a run with the key down). A full queue empties itself, key up
   (counted). A key held down longer than CWKEY_MAX_DOWN_MS without a
   break, whatever the words say, is cut: the queue emptied, the key up
   until the next gate word (counted). The 5 ms raised-cosine ramp (tx.c)
   shapes every edge. */

#ifndef CWKEY_H
#define CWKEY_H

#define CWKEY_N 32              /* runs queued at most (a power of 2) */
#define CWKEY_SPMS 48           /* samples a ms */
#define CWKEY_MAX_DOWN_MS 1500  /* longest key-down: a 5 WPM dash is 720 ms */

void cwkey_word(int w);         /* a 64 word (main.c) */
int cwkey_gate(void);           /* 1: the gate is on */
/* One sample, while the transmit bit is on, gate on: 1 key down, 0 up */
int cwkey_step(void);
/* status.c DB000073: underruns (bits 7..0), overflows (15..8), stuck
   keys cut (23..16), each to 255, since the last call */
int cwkey_counts(void);

#endif
