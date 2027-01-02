/* JT9 transmit (jt9_tx.c): one message a press of JT9.BIN's TX key, on the
 * shared transmit path (app/gen_tx.h, its FREQ carrier), its tones and
 * samples from the library (shackbox_jt9.h sbx_jt9_tx_*, crates/jt9: our
 * own, MIT).
 *
 * NOT BENCH-TESTED, never keyed. LOCKED by GEN_TX_BENCH_JT9 0 (gen_tx.h)
 * until a bench check into a dummy load (docs/TX_STATUS.md).
 *
 * What it sends: 85 symbols of 0.576 s (48.96 s), nine tones 1.736 Hz
 * apart, one at a time, tone 0 (the sync) at the page's offset above the
 * dial. USB only, the signal inside JT9_TX_LOW_HZ..JT9_TX_HIGH_HZ (where
 * JT9 receivers look, ours among them). Not on 630 m: tx_guard lets no
 * program but WSPR's press key there (docs/TX_630M.md).
 *
 * How: TX (the operator's touch) arms JT9 after every check
 * (gen_tx_arm); weak_task makes the message once, off the air
 * (jt9_tx_check); then at the next minute it is asked for
 * (gen_tx_start: TXG_SRC_JT9's limits) so that the signal starts about its
 * second 1, in the even or the odd minutes when the page says so (the
 * ones the other station does not send in). After it JT9 is disarmed: one
 * press, one transmission. STOP, EXIT, leaving the app, the microphone's
 * PTT, Transmit OFF and the lock end it at once, waiting or on the air; the
 * dial or the mode changed while it waits ends it too. The time is the
 * GPS's or a fresh PC's (rtos/ontime.h), never the hand-over's.
 * The radio's keying time is not measured: it comes on top of
 * JT9_TX_KEY_AT_MS. */
#ifndef JT9_TX_H
#define JT9_TX_H

#include <stdint.h>
#include "gen_tx.h"

#define JT9_TX_ASK_S     52             /* 48.96 s of symbols, the keying, a margin (TXG_SRC_JT9: 53) */
#define JT9_TX_LOW_HZ    1000
#define JT9_TX_HIGH_HZ   2700
#define JT9_TX_WIDTH_HZ  16             /* nine tones and the last one's width: 15.6 Hz */
#define JT9_TX_KEY_AT_MS 900            /* asked for this far into the minute, as JT65's */
#define JT9_TX_LATE_MS   500            /* .. or this much later at most; else the next one */

/* its own answers, numbered on from gen_tx's */
enum jt9_tx_why {
    JT9_TX_BAD_TEXT = GEN_TX_WHY_END,   /* JT9 cannot carry the text as it is */
    JT9_TX_OFFSET,                      /* the signal outside 1000..2700 Hz */
    JT9_TX_NO_TIME,                     /* no UTC (GPS, or a fresh PC's): no minutes */
    JT9_TX_NO_CALL,                     /* no call of ours set */
    JT9_TX_NOT_630M,                    /* 630 m: not open to JT9 */
    JT9_TX_MOVED,                       /* the dial or the mode changed while it waited */
    JT9_TX_PTT,                         /* the microphone's PTT pressed */
    JT9_TX_WHY_END
};

/* The gui task, the TX key: send @text with the sync tone at @offset_hz, at
 * dial @hz in @mode (kit_radio.h KIT_*), in a minute of @parity (0 even,
 * 1 odd, -1 any). TXG_OK: armed, waiting for its minute. Else why not,
 * nothing armed or asked, in this order: TXG_TX_OFF, TXG_LOCKED,
 * GEN_TX_BUSY, TXG_NO_MODE, JT9_TX_NOT_630M, JT9_TX_OFFSET,
 * JT9_TX_NO_TIME, JT9_TX_NO_CALL, JT9_TX_BAD_TEXT (empty or too long),
 * then gen_tx_check's. */
int jt9_tx_send(const char *text, int offset_hz, int parity, uint32_t hz, int mode);
/* the gui task, every pass (100 ms), with the dial and the mode now */
void jt9_tx_poll(uint32_t hz, int mode);
/* weak_task (VFP: the library is hard-float, the gui task may not call it),
 * often: a message newly accepted made once; nothing is asked for before */
void jt9_tx_check(void);
void jt9_tx_stop(void);                 /* STOP, EXIT, leaving */
int jt9_tx_busy(void);                  /* waiting for its minute, or on the air */
int jt9_tx_on_air(void);                /* asked for or on the air; any task */
int jt9_tx_wait_s(void);                /* waiting: seconds to its start; -1 not waiting */
const char *jt9_tx_text(void);          /* the message waiting or on the air */
/* once after one is over: 1 sent whole, -1 not, and why into *@why (TXG_OK:
 * stopped by the operator); 0 no news */
int jt9_tx_ended(int *why);
int jt9_tx_locked(void);
/* @why for the page, in English */
const char *jt9_tx_why_text(int why);

#endif
