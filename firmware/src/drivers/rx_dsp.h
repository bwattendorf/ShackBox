/* The SHARC's receive options, the ARM's side (rx_dsp.c; the SHARC's side
 * src/dsp/rxopt.h, docs/SHARC_RX.md): what the tasks want, and the words
 * that tell our DSP program. ShackBox's own word 5D kk vv vv, kk the
 * option:
 *
 *     5D 01 00 0v   WFM's de-emphasis: v 0 75 us, 1 50 us
 *
 * The radio task sends them (radio.c, radio_key_poll) when one changes,
 * and all of them again after a mode change (the keyer's resend), only to
 * our own DSP program (stock's has no 5D word). Receive only: none of
 * these words reaches the transmitter, the power or the words that key
 * the radio; rx_dsp_words() makes nothing but 5D words. Host test
 * tests/test_rx_dsp.c. */
#ifndef RX_DSP_H
#define RX_DSP_H

#include <stdint.h>

#define RX_DSP_WORD     0x5Du           /* src/dsp/rxopt.h RXOPT_WORD */
#define RX_DSP_DEEMPH   0x01u           /* kk: WFM's de-emphasis */
#define RX_DSP_MAX_WORDS 1              /* rx_dsp_words()'s most */

/* what the options are to be (set by any task, read by the radio task);
 * -1: not known yet, nothing sent */
struct rx_dsp {
    int deemph50;                       /* 1 50 us, 0 75 us */
};
extern volatile int rx_dsp_deemph50;    /* the wanted de-emphasis, -1 none yet */

/* the de-emphasis word for 50 us (@us50 1) or 75 us */
uint32_t rx_dsp_deemph_word(int us50);

/* The words for @want that @sent does not have yet (all of @want's known
 * options when @resend) into @out (RX_DSP_MAX_WORDS of room); @sent
 * becomes @want. Returns how many. */
int rx_dsp_words(const struct rx_dsp *want, struct rx_dsp *sent, int resend, uint32_t *out);

#endif
