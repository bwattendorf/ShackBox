/* The ALC: SSB's and AM's peak in the transmit IF, our SHARC's 6F word
 * (dsp/tx.c tx_peak), for a band and RF POWER (alc_peak.c; upstream's
 * radio.c alc_level, va3bpf/Open705 bf75c78). */
#ifndef ALC_PEAK_H
#define ALC_PEAK_H

/* the peak, of 32768, for band record @band (0..28; others a middle
 * value) at RF POWER @pct %; within 256 .. 16384 */
int alc_level(int band, int pct);
/* the same for RF POWER @pct held at SET > Function > Max TX Power
 * (tx_guard_power): what radio.c sends (alc_word) */
int alc_peak(int band, int pct);

#endif
