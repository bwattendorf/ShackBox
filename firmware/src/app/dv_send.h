/* D-STAR transmissions the PTT does not make (dv_send.c): a DV memory
 * and a picture sent by the operator's key, and the automatic reply. NOT BENCH-TESTED:
 * nothing here has been on the air. docs/TX_STATUS.md has the bench
 * checks and the reasoning; docs/TX_WATCHDOG.md the sources' limits.
 *
 * All go through radio.c like every transmission (radio_tx_ask with
 * their own tx_guard source, TXG_SRC_DVMEM, TXG_SRC_DVREPLY and
 * TXG_SRC_DVPIC), so the
 * Transmit switch, Max TX Power, the band plan, the region hold, the SWR
 * trip, the time-out timer, SET > DV My Station's and DR's checks, each
 * source's limits and the automatic-transmit watchdog all hold. While one
 * is keyed the voc task puts its audio (the memory, or silence for a
 * reply) into D-STAR's AMBE encoder in place of the microphone's
 * (dv_send_mic), and a reply's header goes to the caller (dv_send_ur);
 * every other transmission, a PTT's above all, is untouched: the choice
 * is made by tx_guard_keyed_src(), the source radio.c keyed.
 *
 * Each has a one-line bench switch, 0 here, and the USB console's "dvtx
 * unlock mem|reply|pic" (not saved, for the bench).
 *
 * The automatic reply (MENU > DV > DV A-RPLY) answers a D-STAR call addressed
 * to our call (its UR is SET > My Station's call) with our header to the
 * caller and about a second of silence, as stock's "ON" does. Only while
 * the control operator is at the radio (47 CFR 97.109(b), 97.7): the page's
 * REPLY TX key arms it by a touch on the panel, it is OFF at every start
 * (never saved), it stays ON until the key is pressed again (no touch is
 * asked for since 2026-12-29), and it turns OFF by itself when Transmit
 * goes OFF or when the radio leaves DV, and a badge
 * on every screen says it is ON. A call heard through a repeater (RPT1 not
 * empty or DIRECT) is not answered, nor the same caller twice in
 * DV_REPLY_SAME_MS. The saved Auto Reply choice (settings.dv_reply) only
 * chooses the kind: ON (our call) is the one sent; VOICE and POSITION are
 * not built and send nothing.
 *
 * The DV memory: up to DV_SEND_MEM_MAX_S of 8 kHz audio pushed by its
 * player (dv_send_mem_put) as it goes out: VOICE MEM's SEND in D-STAR
 * (vmem_send.c).
 *
 * The picture (MENU > DV > PICTURE's SEND key; the packets app/pic.c's): sent
 * whole in fast data, no voice (dv_send_frame, modes/dstar.c's frames in
 * place of the encoder's), to the route MENU > DV > CS has. All its data is in
 * memory before the key-up and is at most DV_SEND_PIC_MAX_S long; once it
 * is out the transmitter is let go.
 *
 * Voice with it, as an ID-52 does: while the PTT is held (tx_guard_talking:
 * pressed during it) the microphone goes out and the picture beside it, at
 * about a quarter of its speed; let go, the picture is fast again. Over
 * while the PTT is held, the voice goes on until it is let go. The time:
 * tx_guard_left_ms, a little before which the picture is stopped, its rest
 * for another touch. */
#ifndef DV_SEND_H
#define DV_SEND_H

#include <stdint.h>

struct call_entry;

enum { DVS_MEM, DVS_REPLY, DVS_PIC, DVS_KINDS };

/* -- The bench switches: ONE LINE EACH. All 1 since the
 * release candidate (Bruce, 2026-12-25). 0: refused "TX locked (bench
 * check first)" unless the USB console's "dvtx unlock mem|reply" (not
 * saved) unlocked it. Set 1 only after its bench check in
 * docs/TX_STATUS.md passed on the radio (dummy load, 1 %, the SDR, a
 * second D-STAR radio decoding). */
#ifndef DV_SEND_BENCH_MEM
#define DV_SEND_BENCH_MEM   1
#endif
#ifndef DV_SEND_BENCH_REPLY
#define DV_SEND_BENCH_REPLY 1
#endif
#ifndef DV_SEND_BENCH_PIC               /* not on the air yet */
#define DV_SEND_BENCH_PIC   0
#endif

#define DV_SEND_PRESS_MS   3000         /* a start or the arming: the panel touched this recently */
#define DV_SEND_MEM_MAX_S  20           /* the longest memory sent */
#define DV_SEND_PIC_MAX_S  115          /* the longest picture; tx_guard cuts it at 120 */
#define DV_SEND_PIC_END_MS 2000         /* let go this long before tx_guard would cut it */
#define DV_SEND_TAIL       5            /* voice frames after the PTT: what the encoder still has */
#define DV_SEND_RATE       8000         /* the encoder's audio */
#define DV_SEND_RING       2048         /* samples ahead of the encoder, a power of two */
#define DV_REPLY_DELAY_MS  1500         /* the call's end to the reply's key-up */
#define DV_REPLY_HEARD_MS  5000         /* a call older than this when seen: not answered */
#define DV_REPLY_SAME_MS   (5u * 60u * 1000u)   /* the same caller answered once in this */
#define DV_REPLY_CLEAR_MS  500          /* the frequency clear this long before it (chan_listen.h) */
#define DV_REPLY_WAIT_MS   10000        /* not clear this long after it was due: no reply */
#define DV_REPLY_ASK_S     2            /* radio_tx_ask's seconds: the header and ~1 s of silence */

/* -- the locks */
int dv_send_locked(int kind);           /* 1 locked; an unknown kind 1 */
/* @on 1 unlocks when @allowed (the USB console); 0 locks from anywhere
 * (and disarms the reply, stops a memory). 0 done, -1 refused */
int dv_send_unlock(int kind, int on, int allowed);
const char *dv_send_kind_name(int kind);        /* "mem", "reply", "pic"; "" */
int dv_send_kind_of(const char *name);  /* -1 none */

/* -- the automatic reply: the gui task (the page's key, a touch).
 * @on 1: TXG_OK and armed, or why not (nothing armed): TXG_TX_OFF
 * (Transmit OFF, first), TXG_LOCKED (its bench lock; or the radio not in
 * DV), TXG_NO_OPERATOR (the panel not touched in DV_SEND_PRESS_MS).
 * @on 0: OFF, always TXG_OK. */
int dv_reply_arm(int on);
int dv_reply_armed(void);
/* why it last turned OFF by itself (TXG_NO_OPERATOR the idle time,
 * TXG_TX_OFF, TXG_LOCKED, TXG_NO_MODE: the radio left DV), TXG_OK none
 * since it was armed */
int dv_reply_off_why(void);
/* 1 if @e, heard @age_ms ago, is a call the reply answers with our call
 * @my: D-STAR, addressed to us (dv_reply_due), heard direct (no RPT1 or
 * DIRECT), recent, and not our own call */
int dv_reply_wanted(const struct call_entry *e, const char *my, uint32_t age_ms);

/* -- the DV memory: the gui task (the page's key, a touch). @samples at
 * DV_SEND_RATE, 1 .. DV_SEND_MEM_MAX_S s of them. TXG_OK asked, or why
 * not (nothing asked): TXG_TX_OFF, TXG_LOCKED (the lock; not D-STAR;
 * another send or transmission on), TXG_NO_OPERATOR, TXG_NO_MODE (no
 * samples, or too many). */
int dv_send_mem_start(uint32_t samples);
/* the player (one task): up to @n samples into the ring; how many taken */
int dv_send_mem_put(const int16_t *pcm, int n);
/* -- a picture: the gui task (the page's key, a touch). @p, @n bytes of
 * packets (dvpic.h), kept by the caller until dv_send_busy() is no longer
 * DVS_PIC. As dv_send_mem_start; TXG_NO_MODE: none, or too long */
int dv_send_pic_start(const uint8_t *p, uint32_t n);
/* any task: the bytes sent of the last one; all of them: 1 in *@all */
uint32_t dv_send_pic_at(int *all);
int dv_send_pic_s(uint32_t n);          /* the seconds @n bytes take on the air, without voice */
/* any task: the operator talks with the picture going out; in *@left_s
 * (or 0) the seconds it may still go on */
int dv_send_talking(int *left_s);
/* any task: the send stopped (the transmitter let go at the next poll) */
void dv_send_stop(void);
/* the DVS_* being sent (asked or keyed), -1 none */
int dv_send_busy(void);

/* -- the gui task, every 100 ms: the reply's turning OFF and its calls
 * (the RX HISTORY's newest), the sends' ends */
void dv_send_poll(uint32_t now_ms);

/* -- the voc task. The microphone's sample @mic, or in its place the
 * send's while one of ours is keyed (silence for a reply, the memory's,
 * silence once it ran out; a picture's silence, the microphone while the
 * PTT is held) */
int16_t dv_send_mic(int16_t mic);
/* D-STAR's header (modes/dstar.c dstar_tx_start): 1 if the transmission
 * being started is a reply, its UR, the caller, in @ur (8 + NUL) */
int dv_send_ur(char ur[9]);

/* a picture's frame (modes/dstar.c dstar_tx_data): 0 none is keyed. @f as
 * it comes: the voice's frame, sent while the PTT is held */
int dv_send_frame(const uint8_t silence[9], uint8_t *f);

/* the console's "dvtx" lines for these (dv_tx_cmd.c) */
void dv_send_say(void);
/* the power-on state; the tests' fresh start */
void dv_send_init(void);

#endif
