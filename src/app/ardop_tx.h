/* ARDOP transmit (ardop_tx.c): the frames of shackbox-modes' ARDOP ARQ
 * session (shackbox_ardop.h sbx_ardop_*: 12 kHz audio, 4FSK, 4PSK, 8PSK
 * and 16QAM, 200 to 2000 Hz wide, centred on 1500 Hz) keyed and sent on
 * the shared transmit path (gen_tx.h) as AUDIO, one gen_tx transmission
 * a frame.
 *
 * NOT IN THE FIRMWARE'S BUILD YET, NOT BENCH-TESTED. The firmware has no
 * ARDOP session to run it: no page, no host interface (ardopcf's TCP
 * command and data ports), nobody feeding the receive audio to
 * sbx_ardop_rx_push and nobody calling ardop_tx_poll. This is the
 * transmit end only, host-tested against the library's own session
 * (tests/test_ardop_tx.c); docs/TX_STATUS.md lists what the rest needs.
 * When it is built in it cannot transmit until TX_AUDIO_ARM_ENABLED is 1
 * (src/dsp/TX_AUDIO.md: 4PSK, 8PSK and 16QAM need the linearity B6
 * checks) and then GEN_TX_BENCH_ARDOP (gen_tx.h) locks it until its own
 * bench check.
 *
 * ARQ answers by itself: once the operator's touch (CONNECT, or LISTEN to
 * answer calls) has armed it (ardop_tx_arm), every frame the session has
 * ready is keyed without a touch, each one an automatic key-up under
 * TXG_SRC_ARDOP's limits (tx_guard.c: 9 s a frame, 10 frames with no
 * frame heard back, 240 an hour, 1 s apart) and the operator-idle
 * watchdog. A frame refused, cut or stopped ends the session
 * (sbx_ardop_abort) and the arming: nothing retries by itself.
 *
 * Who calls what: the gui task arms, stops and polls (gen_tx_start is the
 * gui task's, gen_tx.h). OPEN for whoever builds the session: the library
 * is one task's (shackbox_ardop.h), but its receive audio arrives in the
 * radio task. Either that audio is queued to the gui task for
 * sbx_ardop_rx_push, or the whole session moves to the radio task and
 * gen_tx_start is shown safe there (it runs beside gen_tx_poll in that
 * task, which may be simpler); ardop_tx.c does not decide it. */
#ifndef ARDOP_TX_H
#define ARDOP_TX_H

#include <stdint.h>

#define ARDOP_TX_ASK_S   8              /* the longest frame: a 2 s leader, the header, ~4 s of data */
#define ARDOP_TX_LEAD_MS 50             /* silence first: the T/R relays and the SHARC's fade-in */
#define ARDOP_TX_TAIL_MS 20

/* the gui task, the operator's CONNECT or LISTEN: TXG_OK armed, or
 * TXG_TX_OFF, TXG_LOCKED (the bench switch), TXG_NO_OPERATOR */
int ardop_tx_arm(void);
/* every 10 ms, the library's own task (see above); @now_ms the clock the
 * session runs on */
void ardop_tx_poll(uint32_t now_ms);
/* any task: no more frames keyed (a frame on the air ends at gen_tx's
 * next poll, and the session with it) */
void ardop_tx_stop(void);
int ardop_tx_on_air(void);              /* a frame asked for or on the air */
int ardop_tx_why(void);                 /* the last refusal (TXG_*), TXG_OK none */
int ardop_tx_locked(void);              /* its bench switch (or the console) still locks it */

#endif
