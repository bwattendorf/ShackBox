/* RTTY transmit (rtty_tx.c): a line of text as FSK on HF, on the shared
 * transmit path (gen_tx.h, its FREQ carrier) with shackbox-modes'
 * transmitter (shackbox_rtty.h sbx_rtty_tx_*), run by the voc task.
 *
 * NOT BENCH-TESTED (docs/HF_TX_RTTY.md has the checklist). Locked by
 * GEN_TX_BENCH_RTTY (gen_tx.h) until that check; "gen_tx unlock rtty" on
 * the USB console unlocks it for the bench (not saved).
 *
 * How it sends: the SHARC uses the digital modes' modulator (gen_tx's
 * FREQ: radio_tx_digital, the 74 word), which puts the carrier at the
 * dial plus the transmitter's frequency. That is the signal that USB with
 * the page's mark and space as audio tones would make; in LSB the
 * frequencies are negated here, so mark and space fall below the dial as
 * LSB would put them. The tones and the speed are the RTTY page's: mark,
 * shift, baud, reverse.
 *
 * The one way in: rtty_tx_send() (the gui task: the RTTY page's TX line,
 * its OK). Transmit OFF refuses first (TXG_TX_OFF), before anything is
 * kept or asked; then USB or LSB, HF, the line and the settings, nothing
 * else on the air; then the OK arms RTTY (gen_tx_arm: unlocked, a touch
 * on the panel just now) and gen_tx_start asks radio.c for the
 * transmission (radio_tx_ask(RTTY_TX_ASK_S, TXG_SRC_RTTY)), refusing
 * first if the radio is not ready (starting, the DSP loading or held,
 * stock's DSP program, which has no digital modulator). So the switch,
 * the band plan, the power ceiling, the SWR trip and fold-back, the
 * time-out timer, RTTY's own limits (tx_guard_rules) and the watchdog
 * all hold. The voc task loads the library when keyed (it has the VFP;
 * the gui task has not) and sends. The transmission ends when the text
 * is out, at RTTY_TX_ASK_S + 1 at the latest, with Transmit turned OFF,
 * or the page closing; an ask radio.c did not take within 0.5 s is
 * withdrawn (gen_tx), so it can never key later. One OK, one line: RTTY
 * is disarmed after it. */
#ifndef RTTY_TX_H
#define RTTY_TX_H

#include <stdint.h>

#define RTTY_TX_TEXT  64                /* a line's bytes, its NUL counted: about 11 s at 45.45 bd */
#define RTTY_TX_ASK_S 30                /* the most radio.c gives a request */
#define RTTY_TX_HF_TOP 30000000u        /* HF only, below this: tx_guard checks both sidebands there */

/* The gui task: send @text (Baudot's characters: the rest dropped) with
 * the page's @baud (code 0..3), @mark Hz (0..3900), @shift Hz (20..1000),
 * @reverse, at @hz in @mode (the radio's now). TXG_OK: armed and asked
 * for (radio.c may still refuse; tx_guard's note says why); else why not,
 * nothing kept, armed or asked:
 *   TXG_TX_OFF      SET > Function > Transmit is OFF (checked first)
 *   TXG_NO_MODE     not USB or LSB
 *   TXG_OUT_OF_BAND not HF (RTTY_TX_HF_TOP), or outside the band plan
 *   TXG_LOCKED      the bench switch (rtty_tx_locked()); empty, too long,
 *                   a bad setting; a transmission (this one, FT8's, any)
 *                   on or waiting; the radio not ready
 *   TXG_NO_OPERATOR the panel not touched just now */
int rtty_tx_send(const char *text, int baud, int mark, int shift, int reverse, uint32_t hz, int mode);
/* the gui task, often: RTTY disarmed once its line is over */
void rtty_tx_poll(void);
int rtty_tx_on_air(void);               /* started, until gen_tx has let go */
int rtty_tx_locked(void);               /* the bench switch: locked */
/* 1 if rtty_tx_send keys in radio mode @mode: USB or LSB (AFSK on gen_tx's
 * FREQ path). The radio's RTTY mode receives only: no FSK keying is built
 * or checked for it, so the page says "pick USB or LSB" (#109 A8) */
int rtty_tx_mode_ok(int mode);
/* the gui task: the page closed, end it (gen_tx lets go at its next poll) */
void rtty_tx_stop(void);

#endif
