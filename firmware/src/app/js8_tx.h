/* JS8 transmit (js8_tx.c): a typed message from the JS8 page's TX line,
 * on the shared transmit path (gen_tx.h, its FREQ carrier), its frames
 * and tones from shackbox-modes (shackbox_js8.h sbx_js8_frames,
 * sbx_js8_tones; ported from JS8Core, MIT).
 *
 * NOT BENCH-TESTED, never keyed. Locked by GEN_TX_BENCH_JS8 (gen_tx.h)
 * until a bench check into a dummy load (docs/TX_STATUS.md); nothing in
 * this branch unlocks it.
 *
 * What it sends: the message's frames (JS8_TX_FRAMES at most), one a
 * slot, each 79 tones of 8-FSK at 12000/samples-a-symbol Hz spacing, tone
 * 0 at the page's offset, as the FREQ carrier's frequency (continuous
 * phase, constant envelope). USB only, HF only, the signal inside
 * JS8_TX_LOW_HZ..JS8_TX_HIGH_HZ. With the JSC dictionary (js8_dict.h) every
 * speed sends text; without it text goes as Huffman (Normal only, as JS8Core
 * without the dictionary) and Fast, Turbo and Slow send heartbeats, CQs and
 * directed commands only. Which of the two is settled at the line's OK, for
 * the whole message: a dictionary loaded after it is for the next one, so
 * that all of a message's frames are of one packing. It is in RAM: nothing
 * here reads the card; a read that failed all the same refuses the message.
 *
 * How it sends: the line's OK (the operator's touch) arms JS8
 * (gen_tx_arm) after every check; then at each of the next slot starts
 * on the GPS's UTC (js8_tx_poll, the gui task) one frame is asked for
 * (gen_tx_start: TXG_SRC_JS8's limits, JS8_TX_ASK_S at most). The voc
 * task (VFP) makes the frame's tones once keyed; js8_task made the whole
 * message once before (js8_tx_check), so one that cannot be sent keys
 * nothing. After the last frame JS8
 * is disarmed: one OK, one message. STOP, closing the page and Transmit
 * OFF end it at once. The start into the slot is the submode's (500, 200,
 * 100, 500 ms) plus the radio's keying time, which is not measured yet. */
#ifndef JS8_TX_H
#define JS8_TX_H

#include <stdint.h>

#define JS8_TX_TEXT    41               /* a line's bytes, its NUL counted */
#define JS8_TX_FRAMES  4                /* frames of one message at most (a touch each 4) */
#define JS8_TX_ASK_S   27               /* Slow's frame, 25.3 s, with margin (TXG_SRC_JS8: 27) */
#define JS8_TX_HF_TOP  30000000u        /* HF only */
#define JS8_TX_LOW_HZ  300              /* the signal inside 300..2700 Hz */
#define JS8_TX_HIGH_HZ 2700
#define JS8_TX_RATE    24000            /* the FREQ carrier's samples a second */

/* 0: submode @sub_i (js8_rx.h js8_subs) with tone 0 at @hz fits inside
 * JS8_TX_LOW_HZ..JS8_TX_HIGH_HZ; -1 not */
int js8_tx_fits(int sub_i, int hz);
/* the FREQ carrier's value (Q15 of 4000 Hz) for tone @tone (0..7) of
 * submode @sub_i with tone 0 at @base_hz; -1 bad */
int js8_tx_q15(int sub_i, int base_hz, int tone);

/* The gui task, the line's OK: send @text (printable ASCII, upper case
 * as JS8 sends it) in submode @sub_i, tone 0 at @base_hz, at @hz in
 * @radio_mode. TXG_OK: armed, its first frame at the next slot; else why
 * not, nothing kept, armed or asked:
 *   TXG_TX_OFF      SET > Function > Transmit OFF (checked first)
 *   TXG_NO_MODE     the radio not in USB
 *   TXG_OUT_OF_BAND not HF, or outside the band plan
 *   TXG_LOCKED      the bench switch (js8_tx_locked()); the signal
 *                   outside 300..2700 Hz; empty, too long or not printable
 *   GEN_TX_BUSY     a transmission on or waiting
 *   GEN_TX_NOT_READY no UTC time (the GPS's): no slots
 *   TXG_NO_OPERATOR the panel not touched just now */
int js8_tx_send(const char *text, int sub_i, int base_hz, uint32_t hz, int radio_mode);
/* the gui task, often (the page's update): the next frame asked for at its
 * slot's start, disarmed once the message is over */
void js8_tx_poll(void);
/* js8_task (VFP: the library is hard-float, the gui task may not call it),
 * often: a message newly accepted made once, frames and tones, before
 * anything is keyed for it. js8_tx_poll asks for no frame until it has
 * been; one the library refuses ends there (js8_tx_refused), not on the air */
void js8_tx_check(void);
void js8_tx_stop(void);                 /* STOP, the page closed */
int js8_tx_busy(void);                  /* a message under way (waiting for a slot or on the air) */
int js8_tx_frame(void);                 /* the frame on the air or next, from 0 */
int js8_tx_frames(void);                /* the message's frames, 0 not known yet */
int js8_tx_refused(void);               /* the library refused the message (it cannot be sent) */
int js8_tx_last_why(void);              /* the last frame's start refusal, TXG_OK none */
int js8_tx_locked(void);                /* the bench switch: locked */
int js8_tx_near(void);                  /* a message waiting for its slot, or anything on the air: the
                                           dictionary's file is not read then (any task) */

#endif
