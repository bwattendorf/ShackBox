/* XARA transmit (XARA.BIN): the modem's 12 kHz audio sent on the shared
 * transmit path (app/gen_tx.h) as AUDIO, one gen_tx transmission a frame.
 *
 * NOT BENCH-TESTED, AND LOCKED. It cannot transmit until
 * TX_AUDIO_ARM_ENABLED is 1 (src/dsp/TX_AUDIO.md) and then
 * GEN_TX_BENCH_XARA (gen_tx.h, 0) locks it until its own bench check
 * (docs/TX_STATUS.md; the console's "gen_tx unlock xara" for that check).
 * Transmit is OFF at power-on and Max TX Power 100 % (tx_enable.h), as in
 * ShackBox: the app reads the same settings.
 *
 * ARQ answers by itself: once the operator's CONNECT has armed it (a
 * touch: xara_tx_arm, then tx_guard_xara_session) every frame the session
 * has ready is keyed without a touch, each one an automatic key-up under
 * TXG_SRC_XARA's limits (tx_guard.c: 9 s a frame,
 * 60 an hour, or 240 in the operator's session, 1 s apart),
 * the band plan, the SWR trip and the time-out
 * timer, as every other source. A frame refused, cut or stopped ends the
 * session (xara_tx_failed: xara.c aborts it): nothing retries by itself.
 *
 * The station's ID: the library's own (shackbox-modes xara-phy cwid, CW
 * at the end of each session and every 10 minutes in it, 47 CFR 97.119),
 * part of the modem's audio, so it goes out as a frame does.
 *
 * Listening first (#308; drivers/chan_listen.h: how it judges, and
 * what it can not hear): a call to a station that has not answered yet
 * waits for a clear frequency, CHAN_FIRST_MS of it before the first and
 * CHAN_AGAIN_MS before a repeat. The modem counts its time in samples, so
 * while a call is held it gets none (xara_tx_held: xara.c) and none of its
 * calls or time-outs is used up. After CHAN_GIVE_UP_MS of waiting in all
 * the session is given up (xara_tx_no_channel); the operator's CALL ANYWAY
 * (a touch) lets this CONNECT's calls out. Connected, nothing waits.
 *
 * Who calls what: XARA's task (xara.c) is the only caller of the library;
 * it gives this the modem's transmit audio every block (xara_tx_audio),
 * which goes into a ring ahead of gen_tx; gen_tx's poll (the radio task)
 * takes it from there. The first XARA_TX_PREFILL samples are put in the
 * ring before the frame is asked for, so gen_tx never waits on the modem.
 * While a frame is on the air the modem hears silence (xara.c). */
#ifndef XARA_TX_H
#define XARA_TX_H

#include <stdint.h>

#define XARA_TX_ASK_S    8              /* a frame at most: under TXG_SRC_XARA's 9 s */
#define XARA_TX_LEAD_MS  50             /* silence first: the T/R relays, the SHARC's fade-in */
#define XARA_TX_TAIL_MS  20
#define XARA_TX_RING     12288          /* samples ahead of gen_tx: 1 s at 12 kHz */
#define XARA_TX_PREFILL  1200           /* 100 ms of the frame before it is asked for */

/* the gui task, the operator's CONNECT: TXG_OK armed, or TXG_TX_OFF
 * (first), TXG_LOCKED (the bench lock), TXG_NO_OPERATOR (no touch) */
int xara_tx_arm(void);
/* XARA's task, a session begins: its calls wait for a clear frequency */
void xara_tx_session(void);
/* XARA's task: the receive sound, 12 kHz, while nothing of ours is on the
 * air; @bw the bandwidth we call with */
void xara_tx_hear(const int16_t *s, int n, int bw, uint32_t now_ms);
/* XARA's task, every block: the modem's transmit audio and its PTT */
void xara_tx_audio(const int16_t *s, int n, int ptt, uint32_t now_ms);
/* XARA's task, every 10 ms */
void xara_tx_poll(uint32_t now_ms);
/* XARA's task: the session over in order: nothing more keyed, disarmed,
 * tx_guard's session limit off */
void xara_tx_end(void);
/* any task: no more frames keyed, at once (a frame on the air ends at
 * gen_tx's next poll) */
void xara_tx_stop(void);

int xara_tx_held(void);                 /* a call waits for a clear frequency: the modem gets no samples */
int xara_tx_waiting(void);              /* XARA's task: CHAN_W_LISTEN or CHAN_W_BUSY; CHAN_W_GO not held */
int xara_tx_may_anyway(void);           /* XARA's task: CALL ANYWAY may be offered */
/* the gui task, the operator's CALL ANYWAY (a touch) in the session CONNECT
 * armed: TXG_OK, or as xara_tx_arm; never arms a stopped one */
int xara_tx_anyway(void);
int xara_tx_no_channel(void);           /* 1: the last session given up, the frequency never clear */
int xara_tx_on_air(void);               /* a frame asked for or on the air */
int xara_tx_failed(void);               /* a frame refused, cut or stopped: end the session (taken: 0 after) */
int xara_tx_why(void);                  /* the last refusal (TXG_*), TXG_OK none */
int xara_tx_locked(void);               /* its bench switch (or the console) still locks it */
int xara_tx_sound_built(void);          /* the ARM's transmit audio is compiled in (TX_AUDIO_ARM_ENABLED) */
int xara_tx_frames(void);               /* frames asked for this session */
int xara_tx_underruns(void);            /* samples gen_tx wanted before the ring had them */

#endif
