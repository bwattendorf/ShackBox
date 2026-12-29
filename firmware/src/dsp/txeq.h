/* ShackBox: the voice transmitter's equaliser (SSB and DSB, the
 * microphone only), ten bands, run by tx.c before COMP, the TBW's filter
 * and the limiter. So whatever the bands do, the TBW still sets the
 * signal's width and the limiter still holds |z| at the ALC's peak.
 *
 * Each band a peaking filter with its own frequency, gain and Q. The ranges
 * are those of Craig N6MUD's 705-ESSB-DSP (MIT), so a profile made there
 * can be entered as it is.
 *
 * The ARM's word 5E (OFF at the start, and until the ARM says):
 *   5E 00 00 0e   e 1 on, 0 off
 *   5E 01 bb gg   band bb (0..9) to gg half dB, signed, -36..36 (-18..+18 dB)
 *   5E 2b hhhh    band b's frequency, 40..6000 Hz (txeq_hz at the start)
 *   5E 3b 00qq    band b's Q, qq / 20, 1..200 (0.05..10; 1.4 at the start)
 *   other bands or values: ignored
 * Taken at the start of each transmission (txeq_start), never in one. */
#ifndef TXEQ_H
#define TXEQ_H

#define TXEQ_BANDS 10
#define TXEQ_MAX 36             /* half dB */
#define TXEQ_HZ_MIN 40
#define TXEQ_HZ_MAX 6000
#define TXEQ_Q_MAX 200          /* twentieths */
#define TXEQ_Q_DEF 28
#define TXEQ_CLAMP 8.0f         /* the most it gives out: 18 dB over full scale, as the 7E 04 test */

extern const short txeq_hz[TXEQ_BANDS];

void txeq_word(int w);
void txeq_start(void);
/* one microphone sample at full scale 1 */
float txeq_run(float x);

#endif
