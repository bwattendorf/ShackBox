/* CW keying: shackbox-modes' keyer (shackbox_cw.h, sbx_cw_*, a tick a
 * ms) turned into the SHARC's 64 words (dsp/cwkey.h), which turn the
 * carrier on and off per element with the transmitter's own 5 ms
 * raised-cosine ramp (dsp/tx.c). No hardware here: radio.c sends the
 * words; the host tests run it (tests/test_cw_key.c).
 *
 * The one way CW text goes out: cw_key_send() (any task but the radio
 * task: the keyer memories' kmem_send(), its only caller). It asks
 * tx_guard first (Transmit OFF refuses, TXG_TX_OFF, before anything is
 * queued), then loads the text into the idle keyer for the radio task
 * and asks for the transmission by radio_tx_ask(CW_KEY_ASK_S,
 * TXG_SRC_CW) only, so the switch, the band plan, the power ceiling
 * (the drive, as every mode), the SWR trip and fold-back, the time-out
 * timer, CW's own key-down limit (tx_guard_rules: 60 s) and the automatic-transmit watchdog all
 * hold. The radio task (radio.c tx_poll) takes the text when it takes
 * that request, keyed or refused, so a refused message never goes out
 * later (and anyone else's request taken first drops it).
 *
 * Semi break-in: the transmitter (T/R, the PA's bias) is held while the
 * keyer says so (sbx_cw_ptt: text going out, or its hang time after the
 * last element, CW_KEY_HANG_MS) and until the last element queued has
 * been played and ramped down; the carrier itself follows the key alone.
 *
 * Timing: the radio task runs about every 10 ms, so the keyer is ticked
 * in bursts, CW_KEY_LEAD_MS ahead of the air, and its key line sent as
 * runs ("down 36 ms", "up 36 ms"). The SHARC plays them at 48 samples a
 * ms, so every element is exactly as long as the keyer made it as long
 * as the radio task is never later than the lead. Later than that, the
 * SHARC's queue runs dry and the key goes UP (dsp/cwkey.h counts it).
 *
 * The stuck key: a key-down longer than CW_KEY_MAX_DOWN_MS without a
 * break (no element is: a 6 WPM dash is 600 ms) aborts the keyer and
 * cuts the transmission (radio.c); the SHARC cuts it as well on its own
 * count (dsp/cwkey.h), and an empty queue is key up. */
#ifndef CW_KEY_H
#define CW_KEY_H

#include <stdint.h>

/* a message's bytes, its NUL counted: the library's keyer queue (crates/cw
 * keyer.rs QUEUE, 256 bytes in a ring: 255 a message, emptied by
 * sbx_cw_abort before each). So a CW text macro (SBX_MACRO_TEXT_MAX, 160)
 * and a KEYER memory filled in (KMEM_LEN * 2) fit whole (#109 A3; it was
 * 96, and longer messages were refused as if KEY SPEED were wrong) */
#define CW_KEY_TEXT        256
#define CW_KEY_WPM_MIN     6            /* KEY SPEED's range, stock's 6..48 WPM (the library keys 5..60) */
#define CW_KEY_WPM_MAX     48
#define CW_KEY_WPM_DEF     20           /* the keyer's speed when none is saved (main.c) */
#define CW_KEY_LEAD_MS     60           /* the keyer ahead of the air */
#define CW_KEY_HANG_MS     200          /* T/R held after the last element: the library's (> the lead) */
#define CW_KEY_MAX_DOWN_MS 1500         /* longest key-down; the SHARC's CWKEY_MAX_DOWN_MS */
#define CW_KEY_WORDS       8            /* 64 words a poll at most */
#define CW_KEY_RAMP_MS     5            /* dsp/tx.c RAMP_N */
#define CW_KEY_SLACK_MS    10           /* the words on their way, and a margin */
#define CW_KEY_ASK_S       30           /* radio_tx_ask's seconds (radio.c's most) */

/* the SHARC's words (dsp/cwkey.h) */
#define CW_KEY_GATE_ON  0x64C00000u     /* before the transmit bit goes on */
#define CW_KEY_GATE_OFF 0x64800000u     /* after it is off again */
/* a run: the key @down for @ms (1..65535) */
#define CW_KEY_WORD(down, ms) (0x64000000u | ((down) ? 0x10000u : 0) | ((uint32_t)(ms) & 0xFFFF))

/* Any task but the radio task: send @text (A-Z, 0-9, punctuation,
 * "<AR>" prosigns: the library's) at @wpm (6..48) in @mode (radio.h: the
 * radio's mode now). The text goes into the library's keyer here, while
 * the radio task leaves the keyer alone (nothing waiting, nothing being
 * sent); from then on only the radio task touches it. TXG_OK: the
 * transmission was asked for (tx_guard may still refuse it, and its note
 * says why); else why not, nothing queued or asked:
 *   TXG_TX_OFF  SET > Function > Transmit is OFF (checked first)
 *   TXG_NO_MODE the radio is not in CW or CW-R
 *   TXG_LOCKED  empty, too long (CW_KEY_TEXT), a speed out of range, or
 *               a message still waiting or going out */
int cw_key_send(const char *text, int wpm, int mode);
/* @wpm brought inside CW_KEY_WPM_MIN..CW_KEY_WPM_MAX: KEY SPEED's range
 * (app/radio_ui.c), so every speed it can be set to is one SEND takes */
static inline int cw_key_wpm_clamp(int wpm)
{
    return wpm < CW_KEY_WPM_MIN ? CW_KEY_WPM_MIN : wpm > CW_KEY_WPM_MAX ? CW_KEY_WPM_MAX : wpm;
}
/* The keyer's speed at start (app/main.c) from the settings file: KEY
 * SPEED's saved @wpm when the MULTI items were saved (@saved) and it is
 * in SEND's range, else CW_KEY_WPM_DEF. A file whose MULTI items were
 * saved before KEY SPEED ever was holds 0 there: SEND would refuse
 * every message at 0 WPM. */
static inline int cw_key_wpm_start(int saved, int wpm)
{
    return saved && wpm >= CW_KEY_WPM_MIN && wpm <= CW_KEY_WPM_MAX ? wpm : CW_KEY_WPM_DEF;
}
/* The antenna sweep's CW ID (app/sweep_tx.c, its only caller): as
 * cw_key_send, the same checks and answers, but asked by
 * radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_SWEEP_ID), so tx_guard takes it only
 * inside an open sweep, once, and the drive is the sweep's
 * (tx_guard_sweep_drive). Its text goes out with that request only. */
int cw_key_send_id(const char *text, int wpm, int mode);
/* 1 while a message waits for the radio task or goes out (any task) */
int cw_key_busy(void);

/* -- the radio task (radio.c tx_poll) */
/* Every request taken (not the PTT's), with who asked: 1 CW's text is
 * there and @src is the source it was queued for, TXG_SRC_CW
 * (cw_key_send) or TXG_SRC_SWEEP_ID (cw_key_send_id) (keyed CW is
 * wanted: cw_key_start, or cw_key_stop if it is refused); 0 none, or
 * another's request, which drops the text (a message never goes out with
 * someone else's). */
int cw_key_take(int src);
/* the transmitter is on (after tx_on): the keyer starts at @now_ms */
void cw_key_start(uint32_t now_ms);
/* Every poll while keyed CW: the keyer ticked up to @now_ms + the lead,
 * its runs into @w (CW_KEY_WORDS at most), *@n of them, to send in
 * order. CW_KEY_HOLD: keep the transmitter on; CW_KEY_END: let it go
 * (the keyer done, its hang time over and the last element played out);
 * CW_KEY_STUCK: the key was down too long, the keyer aborted: cut now. */
enum { CW_KEY_END, CW_KEY_HOLD, CW_KEY_STUCK };
int cw_key_poll(uint32_t now_ms, uint32_t *w, int *n);
/* the transmitter is off, or the request refused: the keyer stopped,
 * its text dropped */
void cw_key_stop(void);

#endif
