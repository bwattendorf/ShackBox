/* SET > Tone Control/TBW's SSB RX HPF / LPF (passband.c): the receive
 * passband narrowed from below and above, as stock's "SSB RX HPF/LPF".
 *
 * The SHARC takes the passband in the 20 word (src/dsp/main.c,
 * receiver_word; drivers/radio.c sends one per filter):
 *     20 ff LL HH   low edge ((ff & 3) << 8 | LL) - 0x280 in 12.5 Hz
 *                   (signed), high edge HH in 25 Hz
 * The HPF raises the low edge, the LPF lowers the high one; the filter's
 * own edges stay where they are narrower. The logic alone, the same on
 * the radio and in the tests (src/tests/test_passband.c). */
#ifndef PASSBAND_H
#define PASSBAND_H

#include <stdint.h>

#define PASSBAND_STEP     100           /* Hz, a touch of - or + */
#define PASSBAND_HPF_MAX  2000          /* Hz; 0 is OFF */
#define PASSBAND_LPF_MIN  500           /* Hz; 0 is OFF, above PASSBAND_LPF_MAX */
#define PASSBAND_LPF_MAX  2400
#define PASSBAND_MIN_W    100           /* Hz: the narrowest passband made */

/* @hpf moved a step (@dir +1 / -1): OFF (0), 100 .. 2000 Hz, kept a step
 * under @lpf when that is on. Not a valid value: OFF. */
int passband_hpf_step(int hpf, int lpf, int dir);
/* @lpf moved a step: 500 .. 2400 Hz, then OFF (0) above; kept a step over
 * @hpf. Not a valid value: OFF. */
int passband_lpf_step(int lpf, int hpf, int dir);
/* the settings' bytes (Hz / 100, settings.h ssb_hpf, ssb_lpf) as Hz; not
 * valid: OFF */
int passband_hpf_hz(uint8_t code);
int passband_lpf_hz(uint8_t code);

/* the 20 word @w with @hpf, @lpf applied (Hz, 0 OFF); any other word as
 * it is. At least PASSBAND_MIN_W wide. */
uint32_t passband_word(uint32_t w, int hpf, int lpf);
/* the edges, Hz, of a 20 or 21 word: 1; else 0 */
int passband_edges(uint32_t w, int *lo, int *hi);
/* The audio edges @lo..@hi (passband_edges) as radio frequencies, Hz from
 * the station's displayed frequency, for the scope. @bfo: the carrier's
 * offset from the display, the 11 word's (CW: the pitch, 600; SSB, AM,
 * FM: 0). The upper side (USB, CW, AM, FM): audio = rf - display + bfo;
 * the lower (@lower: LSB, and RTTY, whose display is the mark):
 * audio = display + bfo - rf. *@rf_lo <= *@rf_hi. */
void passband_rf(int lo, int hi, int lower, int bfo, int *rf_lo, int *rf_hi);

/* PBT, the passband moved (an IF shift): both edges of a 20 word, or the
 * centre of a narrow 21 word, by @shift Hz; the width kept. The low edge
 * stays at 0 Hz or above, the high one within the 20 word's 6375 Hz, and a
 * narrow centre within its 12 bits' 2559 Hz (the move is cut short
 * there); FM's 21 words (no centre) and other words as they are. The PBT
 * dial steps PASSBAND_SHIFT_STEP up to PASSBAND_SHIFT_MAX either way
 * (passband_shift_step); 0 is none. */
#define PASSBAND_SHIFT_STEP 50
#define PASSBAND_SHIFT_MAX  1200
uint32_t passband_shift_word(uint32_t w, int shift);
/* @shift moved @dir steps (+ up, - down), within +-PASSBAND_SHIFT_MAX; not
 * a multiple of the step: from 0 */
int passband_shift_step(int shift, int dir);
/* 1: @shift is one the dial gives (a step's multiple within the ends) */
int passband_shift_ok(int shift);

/* The receive filter's shape, our SHARC program's 70 word (src/dsp/main.c,
 * filt_proto.h): SHARP, the elliptic filter it always had, or SOFT (no
 * ripple, the same width at -6 dB, gentler skirts, about half the
 * ringing). Kept as bits per mode group (settings.h rx_soft): SSB (USB,
 * LSB) and CW (CW, CW-R); RTTY and AM stay SHARP. */
#define PASSBAND_SHARP    0
#define PASSBAND_SOFT     1
#define PASSBAND_SOFT_SSB 0x01
#define PASSBAND_SOFT_CW  0x02
uint32_t passband_shape_word(int shape);    /* not SOFT: SHARP's */

/* SSB's TX bandwidth (TBW): the low byte of the 22 word (the mode),
 * as stock's ARM sends it [VM: docs/ic705/DSP.md, "NB and NR levels,
 * TBW, COMP"]: WIDE 13, MID 19, NAR 1C. Our SHARC program reads bits
 * 3..2 as the low edge (100, 200, 300, 500 Hz) and bits 1..0 as the
 * high one (2500, 2700, 2800, 2900 Hz): WIDE 100..2900, MID 300..2700,
 * NAR 500..2500 (src/dsp/tx.c tx_tbw; the edges [inferred], stock's
 * defaults as recalled, its TBW menu not opened). */
#define PASSBAND_TBW_WIDE 0
#define PASSBAND_TBW_MID  1             /* the default: what Open705's SSB always sent */
#define PASSBAND_TBW_NAR  2
/* Wide SSB (#165), bytes 20 and 21: 100..4000 and 100..5000 Hz, the
 * microphone in USB and LSB only (dsp/tx.c). Never a default: chosen by
 * the operator. The transmit guard must count the wider signal first
 * (tx_guard_set_ssb_wide; radio.c filter_words does both). */
#define PASSBAND_TBW_4K   3
#define PASSBAND_TBW_5K   4
/* @tbw's high edge when it is a wide one, 4000 or 5000; else 0 */
int passband_tbw_wide_hz(int tbw);
/* the 22 word @w with @tbw's byte; @tbw not valid: MID */
uint32_t passband_tbw_word(uint32_t w, int tbw);
/* the edges, Hz, a 22 word's TBW byte gives (as tx.c reads it) */
void passband_tbw_edges(uint32_t w, int *lo, int *hi);

#endif
