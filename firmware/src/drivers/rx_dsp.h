/* The SHARC's receive options, the ARM's side (rx_dsp.c; the SHARC's side
 * src/dsp/rxopt.h, nb.h; docs/SHARC_RX.md): what the tasks want, and the
 * words that tell our DSP program:
 *
 *     5D 01 00 0v   ShackBox's: WFM's de-emphasis, v 0 75 us, 1 50 us
 *     5D 02 vv vv   ShackBox's: RTTY's twin peak filter (MULTI > TPF), bit 15
 *                   on, bits 11..0 the RTTY page's shift, Hz
 *     5D 03 vv vv   ShackBox's: the transmit monitor (MULTI > MONITOR), to the
 *                   headphones: bit 15 on, bits 7..0 the level, 0..100 %
 *     5D 04 vv vv   ShackBox's: the FILTER page's manual notch, 05 its CW
 *                   peak, 06 bass and treble (src/dsp/rxf.h): on what is
 *                   heard alone, no decoder's audio
 *     24 DD WW LL   stock's: the noise blanker's DEPTH - 1, WIDTH and
 *                   LEVEL as 0..255 (docs/ic705/DSP.md, "NB and NR levels")
 *     46 00 00 LL   stock's: the noise reduction's level, 0..15
 *
 * The radio task sends them (radio.c, radio_key_poll) when one changes,
 * and all of them again after a mode change (the keyer's resend), only to
 * our own DSP program. NB and NR on or off stay in the 00 word as before
 * (radio.c func_word). Receive only: none of these words reaches the
 * transmitter, the power or the words that key the radio; rx_dsp_words()
 * makes nothing but 5D, 24 and 46 words. Host test tests/test_voice_set.c. */
#ifndef RX_DSP_H
#define RX_DSP_H

#include <stdint.h>

#define RX_DSP_WORD     0x5Du           /* src/dsp/rxopt.h RXOPT_WORD */
#define RX_DSP_DEEMPH   0x01u           /* kk: WFM's de-emphasis */
#define RX_DSP_TPF      0x02u           /* kk: RTTY's twin peak filter */
#define RX_DSP_MON      0x03u           /* kk: the transmit monitor */
#define RX_DSP_NB_WORD  0x24u           /* stock's NB word (src/dsp/nb.h) */
#define RX_DSP_NR_WORD  0x46u           /* stock's NR word (src/dsp/nr.h) */
#define RX_DSP_NOTCH    0x04u           /* kk: the manual notch (src/dsp/rxf.h) */
#define RX_DSP_PEAK     0x05u           /* kk: the CW peak */
#define RX_DSP_TONE     0x06u           /* kk: bass and treble */
#define RX_DSP_MAX_WORDS 8              /* rx_dsp_words()'s most */

/* what the options are to be (set by any task, read by the radio task) */
struct rx_dsp {
    int deemph50;                       /* 1 50 us, 0 75 us; -1 not known yet */
    uint32_t nb;                        /* the 24 word; 0 not known yet */
    uint32_t nr;                        /* the 46 word; 0 not known yet */
    uint32_t tpf;                       /* the 5D 02 word; 0 not known yet */
    uint32_t mon;                       /* the 5D 03 word; 0 not known yet */
    uint32_t notch, peak, tone;         /* the 5D 04, 05, 06 words; 0 not known yet */
};
extern volatile int rx_dsp_deemph50;    /* the wanted de-emphasis, -1 none yet */
extern volatile uint32_t rx_dsp_nb;     /* the wanted NB word, 0 none yet */
extern volatile uint32_t rx_dsp_nr;     /* the wanted NR word, 0 none yet */
extern volatile uint32_t rx_dsp_tpf;    /* the wanted TPF word, 0 none yet */
extern volatile uint32_t rx_dsp_mon;    /* the wanted monitor word, 0 none yet */
extern volatile uint32_t rx_dsp_notch, rx_dsp_peak, rx_dsp_tone;        /* the listening filters', 0 none yet */

/* the de-emphasis word for 50 us (@us50 1) or 75 us */
uint32_t rx_dsp_deemph_word(int us50);
/* the NB word for LEVEL @level_pct (0..100 %), WIDTH @width (0..100) and
 * DEPTH @depth (1..10) as stock shows them; each held to its range.
 * LEVEL 50 %, WIDTH 50, DEPTH 8 make stock's default, 24077F80 */
uint32_t rx_dsp_nb_word(int level_pct, int width, int depth);
/* the NR word for level @level (0..15, held to it) */
uint32_t rx_dsp_nr_word(int level);
/* the TPF word: on if @on, the shift @shift_hz (held to 0..4095) */
uint32_t rx_dsp_tpf_word(int on, int shift_hz);
/* the monitor word: on if @on, the level @level_pct (held to 0..100) */
uint32_t rx_dsp_mon_word(int on, int level_pct);
/* the manual notch's: on if @on, at @hz (held to 100..3500), @width 0 wide,
 * 1 mid, 2 narrow (anything else mid) */
uint32_t rx_dsp_notch_word(int on, int hz, int width);
/* the CW peak's: on if @on, @width 0 320 Hz, 1 160, 2 80 (anything else 160) */
uint32_t rx_dsp_peak_word(int on, int width);
/* bass and treble, 2 dB steps, held to -5..5 */
uint32_t rx_dsp_tone_word(int bass, int treble);

/* The words for @want that @sent does not have yet (all of @want's known
 * options when @resend) into @out (RX_DSP_MAX_WORDS of room); @sent
 * becomes @want. Returns how many. */
int rx_dsp_words(const struct rx_dsp *want, struct rx_dsp *sent, int resend, uint32_t *out);

#endif
