/* Tone squelch for ShackBox (shackbox-modes, crates/tonesq and
 * crates/shackbox-ffi/src/tonesq_if.rs): CTCSS and DCS detectors, and
 * tone/code sample generators for a later transmit path.
 *
 * Push receive audio or FM discriminator samples (signed 16-bit, any
 * scale, 8000 to 96000 Hz). The signal must still carry its sub-audible
 * part (below 300 Hz): audio already high-passed for the speaker carries
 * no CTCSS or DCS, so feed the discriminator or an unfiltered feed. DCS
 * polarity depends on the discriminator's sign: an inverted feed reads
 * every code inverted.
 *
 * CTCSS: the 50 standard tones (67.0 to 254.1 Hz); found in under 250 ms
 * in tests, neighbouring tones refused by the measured frequency, voice
 * and noise refused by the tone's share of the low-band energy; a hang
 * (default 250 ms) bridges drop-outs; a 180-degree reverse burst closes
 * at once.
 * DCS: 23-bit Golay (23,12) word at 134.4 bit/s, bit 0 first: 9 code
 * bits, 0 0 1, 11 check bits; up to three wrong bits a word put right;
 * opens after 16 consistent windows (about 290 ms after the first
 * word); the 134.4 Hz turn-off code closes at once.
 * Codes are 9-bit values: write them as C octal literals (023 for
 * "DCS 023").
 *
 * Tested on synthetic audio only; never on a radio. The encoders only
 * make samples: nothing here keys the radio, and any use for transmit
 * goes through the firmware's transmit check.
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_TONESQ_H
#define SHACKBOX_TONESQ_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_TONESQ_TURN_OFF_MS 180
#define SBX_TONESQ_REVERSE_MS 180

int  sbx_tonesq_ctcss_count(void);       /* 50 */
int  sbx_tonesq_ctcss_dhz(int i);        /* 670 = 67.0 Hz; -1 if no such */
int  sbx_tonesq_dcs_count(void);         /* 104 */
int  sbx_tonesq_dcs_code(int i);         /* 023 ...; -1 if no such */

/* Receive. Each init returns 0, or -1 if refused (nothing changed). */
int  sbx_tonesq_ctcss_init(int rate_hz);
void sbx_tonesq_ctcss_set_hang_ms(int ms);
void sbx_tonesq_ctcss_reset(void);       /* after tuning */
void sbx_tonesq_ctcss_push(const int16_t *x, int n);
int  sbx_tonesq_ctcss_tone(void);        /* tone index, -1 none */

int  sbx_tonesq_dcs_init(int rate_hz);   /* searches the standard codes */
int  sbx_tonesq_dcs_set_target(int code, int inverted);  /* code -1: search */
void sbx_tonesq_dcs_set_hang_ms(int ms);
void sbx_tonesq_dcs_reset(void);
void sbx_tonesq_dcs_push(const int16_t *x, int n);
int  sbx_tonesq_dcs_detected(int *inverted);  /* code, -1 none */

/* Sample generators (no keying). */
int  sbx_tonesq_ctcss_tx_init(int rate_hz, int dhz, int amplitude);
void sbx_tonesq_ctcss_tx_fill(int16_t *out, int n);
void sbx_tonesq_ctcss_tx_reverse(void);
int  sbx_tonesq_dcs_tx_init(int rate_hz, int code, int inverted, int amplitude);
void sbx_tonesq_dcs_tx_fill(int16_t *out, int n);
void sbx_tonesq_dcs_tx_turn_off(void);

/* FM frequency path: the same generators as above, but the output of
 * sbx_tonesq_ctcss_tx_fill / sbx_tonesq_dcs_tx_fill is Open705 frequency
 * samples (24 kHz, Q15 of 4000 Hz, three per 8 kHz mic sample) at a
 * sub-audible peak deviation dev_dhz (tenths of a hertz). On FM the tone
 * or code is a small deviation under the voice. _fm_init replaces any
 * encoder set by _tx_init; fill, reverse and turn_off are the same
 * functions. Each init returns 0, or -1 if refused (nothing changed).
 * Still only makes samples: nothing keys. */
int  sbx_tonesq_fm_rate(void);             /* 24000 */
int  sbx_tonesq_fm_default_dev_dhz(void);  /* 7500 = 750 Hz */
int  sbx_tonesq_ctcss_fm_init(int dhz, int dev_dhz);
int  sbx_tonesq_dcs_fm_init(int code, int inverted, int dev_dhz);

#ifdef __cplusplus
}
#endif

#endif
