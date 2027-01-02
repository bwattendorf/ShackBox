/* ARDOP transmit (ardop_tx.c): the frames of shackbox-modes' ARDOP ARQ
 * session (shackbox_ardop.h sbx_ardop_*: 12 kHz audio, 4FSK, 4PSK, 8PSK
 * and 16QAM, 200 to 2000 Hz wide, centred on 1500 Hz) keyed and sent on
 * the shared transmit path (gen_tx.h) as AUDIO, one gen_tx transmission
 * a frame, and the station's CW ID (ardop_id.h, 47 CFR 97.119).
 *
 * NOT BENCH-TESTED. Open all the same: GEN_TX_BENCH_ARDOP (gen_tx.h) is
 * 1 since 2026-12-25 (Bruce), its bench checks still to do
 * (docs/TX_STATUS.md, docs/ARDOP_FIRST_CONTACT.md).
 *
 * ARQ answers by itself: once the operator's CONNECT has armed it
 * (ardop_tx_arm, a touch) every frame the session has ready is keyed
 * without a touch, each one an automatic key-up under TXG_SRC_ARDOP's
 * limits (tx_guard.c: 9 s a frame,
 * 60 an hour, or 240 in the operator's ARQ session, 1 s apart).
 * A frame ready inside that second waits it out. A frame refused, cut
 * or stopped ends the session (sbx_ardop_abort) and the arming: nothing
 * retries by itself. ARDOP_TX_HOUR_KEEP frames before the hour's limit
 * ardop_tx_hour_late() says so, and the session is ended in order
 * (ardop.c) instead of being cut in the middle.
 *
 * The ID (97.119: at the end of each communication and every 10 minutes
 * during it, CW at 20 wpm): the call in Morse put in front of a frame, in
 * the same key-down, when (a) it is the session's first frame, (b) the
 * last ID was ARDOP_ID_EVERY_MS ago, or (c) tx_guard will allow no frame
 * after this one (its hour) - and when the frame and the ID
 * fit ARDOP_TX_FIT_MS; else the next frame that fits carries it. None by
 * ARDOP_ID_LATE_MS: ardop_tx_id_late() says so and the session is ended
 * (ardop.c), which sends the closing ID. At the session's orderly end
 * (ardop_tx_close) the ID alone, one more transmission. After the
 * operator's STOP, Transmit OFF, or a frame refused or cut: no ID by
 * itself (it might be why); the page asks the operator to identify.
 *
 * Listening first (#308; chan_listen.h says how it judges, and what it
 * can not hear): the library's own check knows ARDOP frames only, and
 * nothing at all at the first call, its demodulator just set up. So each
 * call (ConReq) waits here for a clear frequency: CHAN_FIRST_MS of it
 * before the first, CHAN_AGAIN_MS before a repeat. After CHAN_GIVE_UP_MS of
 * waiting in all ardop_tx_no_channel() says so and ardop.c ends the
 * session; the operator's CALL ANYWAY (a touch) lets this CONNECT's calls
 * out. Once the far station has answered nothing waits: ARQ. The closing
 * ID of calls nobody answered waits too, ARDOP_TX_ID_WAIT_MS at most, and
 * is then left to the operator's hand.
 *
 * Who calls what: ARDOP's task (ardop.c) arms (on the gui task's CONNECT),
 * polls every 10 ms and is the only caller of the library; it puts each
 * frame's audio (the ID first) in a ring ahead of gen_tx, and gen_tx's
 * poll (the radio task) takes it from there (ardop_tx_audio): the library
 * is never called from the radio task. gen_tx_start claims the path in a
 * critical section (gen_tx.c), so this task may start. */
#ifndef ARDOP_TX_H
#define ARDOP_TX_H

#include <stdint.h>

#define ARDOP_TX_ASK_S   8              /* the longest frame: a 2 s leader, the header, ~4 s of data */
#define ARDOP_TX_LEAD_MS 50             /* silence first: the T/R relays and the SHARC's fade-in */
#define ARDOP_TX_TAIL_MS 20
#define ARDOP_TX_GAP_MS  1050           /* key-up to key-up at least: tx_guard's second, and a little */
#define ARDOP_TX_HOUR_KEEP 8            /* the hour's last frames kept for the end: DISC 5 times, END, the ID */
/* a frame and its ID together at most: inside the ask with room to spare */
#define ARDOP_TX_FIT_MS  (ARDOP_TX_ASK_S * 1000 - ARDOP_TX_LEAD_MS - ARDOP_TX_TAIL_MS - 500)
/* the longest ID a session takes: room left beside a ConReq or a short frame */
#define ARDOP_ID_MAX_MS  (ARDOP_TX_FIT_MS - 1500)
#define ARDOP_TX_ID_WAIT_MS 10000u      /* the closing ID of unanswered calls waits this long for a clear frequency */
#define ARDOP_TX_RING    6144          /* samples ahead of gen_tx, 0.5 s at 12 kHz (ardop.c fills it every 10 ms) */
#define ARDOP_ID_EVERY_MS (8u * 60000u) /* the ID again after 8 min (97.119: 10 at most) */
#define ARDOP_ID_LATE_MS  (9u * 60000u + 30000u)        /* none fitted by 9.5 min: end the session */

enum { ARDOP_ID_NONE, ARDOP_ID_SENDING, ARDOP_ID_SENT, ARDOP_ID_NOT_SENT };

/* ARDOP's task: a new session for @call (the ID's; A-Z 0-9 /, ardop_id.h):
 * its first frame carries the ID. 0, or -1 (no ID can be made of @call,
 * or it is too long to fit with a frame: refuse the session) */
int ardop_tx_session(const char *call, uint32_t now_ms);
/* ARDOP's task, on the operator's CONNECT (a touch, from the gui task):
 * TXG_OK armed, or TXG_TX_OFF, TXG_LOCKED (the bench switch),
 * TXG_NO_OPERATOR */
int ardop_tx_arm(void);
/* ARDOP's task every 10 ms; @now_ms the clock the session runs on */
void ardop_tx_poll(uint32_t now_ms);
/* ARDOP's task: the receive sound, 12 kHz, while nothing of ours is on the
 * air; @bw the bandwidth we call with */
void ardop_tx_hear(const int16_t *s, int n, int bw, uint32_t now_ms);
/* ARDOP's task: the session ended in order (disconnected, timed out,
 * refused): the frame the library still has (the END that answers the
 * far station's DISC), then the closing ID, one transmission, then
 * disarmed. Nothing if no frame was keyed in it. */
void ardop_tx_close(void);
/* any task: no more frames keyed (a frame on the air ends at gen_tx's
 * next poll, and the session with it); no ID */
void ardop_tx_stop(void);
/* the radio task (gen_tx's poll): the ring's samples (gen_tx_mode.audio) */
int ardop_tx_audio(int16_t *out, int n);

/* ARDOP's task: what the listening says now, calling or not: CHAN_L_* */
int ardop_tx_channel(uint32_t now_ms);
/* ARDOP's task: the call held, CHAN_W_LISTEN or CHAN_W_BUSY; CHAN_W_GO not */
int ardop_tx_waiting(void);
int ardop_tx_may_anyway(void);          /* ARDOP's task: CALL ANYWAY may be offered */
/* the gui task, the operator's CALL ANYWAY (a touch) in the session CONNECT
 * armed: TXG_OK, or as ardop_tx_arm; never arms a stopped one */
int ardop_tx_anyway(void);
int ardop_tx_closing(void);             /* 1: the closing ID still to go (it may wait for a clear frequency) */
int ardop_tx_no_channel(void);          /* 1: given up, the frequency never clear: end the session */
int ardop_tx_on_air(void);              /* a frame or the ID asked for or on the air */
int ardop_tx_why(void);                 /* the last refusal (TXG_*), TXG_OK none */
int ardop_tx_locked(void);              /* its bench switch (or the console) still locks it */
int ardop_tx_id_late(void);             /* 1: no ID fitted by ARDOP_ID_LATE_MS: end the session */
int ardop_tx_hour_late(void);           /* 1: the hour has ARDOP_TX_HOUR_KEEP frames left or fewer: end the session */
int ardop_tx_id_state(void);            /* the closing ID: ARDOP_ID_* */
int ardop_tx_frames(void);              /* frames asked for this session */
int ardop_tx_data_pending(void);        /* ardop.c's task: data bytes not yet acknowledged (the library's) */
int ardop_tx_underruns(void);           /* samples gen_tx wanted before the ring had them */

#endif
