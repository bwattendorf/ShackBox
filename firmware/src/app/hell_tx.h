/* FSK Hell transmit (hell_tx.c): a typed line from the HELL page's TX
 * key, on the shared transmit path (gen_tx.h, its FREQ carrier), with
 * shackbox-modes' FM Hell modulator (shackbox_fmhell.h sbx_fmhell_tx_*).
 *
 * NOT BENCH-TESTED. Locked by GEN_TX_BENCH_FSKHELL (gen_tx.h) until the
 * bench check in docs/TX_STATUS.md; "gen_tx unlock fskhell" on the USB
 * console unlocks it for that check (not saved).
 *
 * What it sends: the Hell picture (7 rows, 7 columns a character, 122.5
 * pixels a second, the Feld Hell font) with each pixel a frequency, ink
 * one, blank the other, HELL_FSK_SHIFT (245 Hz) apart: IZ8BLY's FSK-Hell
 * as the HELL page's FSK and FSK-R receive it. One tone at a time, so it
 * rides the digital modes' modulator (constant envelope, no AUDIO checks
 * needed): the carrier at the dial plus the frequency, which is what USB
 * with those audio tones would make; in LSB negated, below the dial as
 * LSB puts the receive audio. FSK: ink on the page's tone, blank 245 Hz
 * above; FSK-R: blank 245 Hz below. Feld Hell (one keyed tone, on-off)
 * is not one tone at a time: it needs the AUDIO carrier and is refused.
 * The modulator takes the middle of the pair in whole Hz: the tones land
 * 0.5 Hz below the page's (245 is odd).
 *
 * How it sends: the line's OK (the operator's touch) arms FSK Hell
 * (gen_tx_arm) and starts at once (gen_tx_start: USB or LSB, HF, the
 * band plan; TXG_SRC_HELL's limits, HELL_TX_ASK_S at most). The voc task
 * loads the modulator once keyed (it has the VFP; the gui task has not)
 * and sends; the transmitter is let go when the line is out. One OK, one
 * line; FSK Hell is disarmed after it. */
#ifndef HELL_TX_H
#define HELL_TX_H

#include <stdint.h>

#define HELL_TX_TEXT    49              /* a line's bytes, its NUL counted: 48 is ~19 s */
#define HELL_TX_ASK_S   30              /* the most radio.c gives a request */
#define HELL_TX_HF_TOP  30000000u       /* HF only: tx_guard checks both sidebands there */
#define HELL_TX_LOW_HZ  300             /* both tones inside 300..2700 Hz */
#define HELL_TX_HIGH_HZ 2700

/* The middle of the pair (Hz from the dial, as the modulator takes it)
 * and which is ink, for the page's @mode (hell_rx.h HELL_FSK: ink low,
 * HELL_FSKR: ink high) and ink @tone_hz. 0, or -1: not FSK, or a tone
 * outside HELL_TX_LOW_HZ..HELL_TX_HIGH_HZ */
int hell_tx_pair(int mode, int tone_hz, int *centre_hz, int *ink_low);

/* The gui task, the line's OK: send @text (the Feld Hell font's
 * characters; the rest dropped by the modulator) in the page's @mode
 * (HELL_FSK or HELL_FSKR) with ink at @tone_hz, at @hz in @radio_mode.
 * TXG_OK: armed and asked for (radio.c may still refuse: tx_guard's note
 * says why); else why not, nothing kept, armed or asked:
 *   TXG_TX_OFF      SET > Function > Transmit OFF (checked first)
 *   TXG_NO_MODE     the radio not in USB or LSB
 *   TXG_OUT_OF_BAND not HF, or outside the band plan
 *   TXG_LOCKED      the bench switch (hell_tx_locked()); Feld Hell or a
 *                   tone out of range; empty or too long; a transmission
 *                   on or waiting; the radio not ready
 *   TXG_NO_OPERATOR the panel not touched just now */
int hell_tx_send(const char *text, int mode, int tone_hz, uint32_t hz, int radio_mode);
void hell_tx_poll(void);                /* the gui task, often: disarmed once the line is over */
void hell_tx_stop(void);                /* the page closed: gen_tx ends it at its next poll */
int hell_tx_on_air(void);               /* started, until gen_tx has let go */
int hell_tx_locked(void);               /* the bench switch: locked */

#endif
