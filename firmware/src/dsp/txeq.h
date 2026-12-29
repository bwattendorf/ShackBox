/* ShackBox: the voice transmitter's equaliser (SSB and DSB, the
 * microphone only), ten bands, run by tx.c before COMP, the TBW's filter
 * and the limiter. So whatever the bands do, the TBW still sets the
 * signal's width and the limiter still holds |z| at the ALC's peak.
 *
 * The ARM's word 5E (OFF at the start, and until the ARM says):
 *   5E 00 00 0e   e 1 on, 0 off
 *   5E 01 bb gg   band bb (0..9, txeq_hz) to gg half dB, signed,
 *                 -24..24 (-12..+12 dB); other bands or gains: ignored
 * Taken at the start of each transmission (txeq_start), never in one. */
#ifndef TXEQ_H
#define TXEQ_H

#define TXEQ_BANDS 10
#define TXEQ_MAX 24             /* half dB */
#define TXEQ_CLAMP 8.0f         /* the most it gives out: 18 dB over full scale, as the 7E 04 test */

extern const short txeq_hz[TXEQ_BANDS];

void txeq_word(int w);
void txeq_start(void);
/* one microphone sample at full scale 1 */
float txeq_run(float x);

#endif
