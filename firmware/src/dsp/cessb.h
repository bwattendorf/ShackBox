/* ShackBox: controlled-envelope SSB (cessb.c): more average power from
 * speech at the same peak. SSB only, off unless the ARM's 6A word has bit 9
 * (tx.c tx_comp); taken at a transmission's start. */
#ifndef CESSB_H
#define CESSB_H

#define CESSB_DELAY 804                 /* samples at 48 kHz: 16.8 ms */

/* the start of a transmission; @half the passband each way of its centre, Hz */
void cessb_start(float half);
/* one sample of SSB's baseband (the passband centred on 0), full scale 0.5
 * as the Weaver stage gives it */
void cessb_run(float *zi, float *zq);

#endif
