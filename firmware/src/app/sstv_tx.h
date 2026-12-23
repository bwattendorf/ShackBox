/* SSTV send (sstv_tx.c): the SSTV page's picture (one received, or one
 * read back from the card's \IC-705\SSTV folder by VIEW) sent as SSTV in
 * a mode the operator picks, on the shared transmit path (gen_tx.h): its
 * FREQ carrier, run by the voc task. SSTV is one tone at a time
 * (1100..2300 Hz, constant envelope): shackbox-modes' encoder gives the
 * tone itself as FREQ samples (sbx_sstv_tx_read_freq), so it needs none of
 * the AUDIO path's checks (TX_AUDIO_ARM_ENABLED). USB only: in USB the
 * carrier at dial + f is the signal USB with that audio tone makes. FM
 * SSTV (the tones as FM deviation) is not this.
 *
 * NOT BENCH-TESTED. Locked by GEN_TX_BENCH_SSTV (gen_tx.h) until the bench
 * check in docs/TX_STATUS.md; "gen_tx unlock sstv" on the USB console
 * unlocks it for that check, not saved.
 *
 * One press of SEND (the operator's touch: gen_tx_arm) = one picture,
 * asked once (radio_tx_ask, TXG_SRC_SSTV's limits: SSTV_TX_ASK_S at most,
 * tries, an hourly budget and a gap between key-ups); never again by
 * itself. The picture is lent by the receiver (sstv_rx_lend) for the
 * transmission: it is not written by the decoder, CLEAR or VIEW, nor given
 * back to the heap, until the transmission is over (the mode's stop, run
 * when gen_tx lets go: sstv_rx_unlend). The
 * modes offered are the library's that end inside SSTV_TX_ASK_S, under
 * the 2 minutes every automatic source keeps to (tx_guard.c): Robot 36
 * and 72, Martin M1 and M2, Scottie S1 and S2, PD90. PD120 (127 s),
 * PD180, Scottie DX and the longer ones are not.
 *
 * Who does what: the gui task sends, polls and stops; the voc task loads
 * the encoder (the mode's start), pulls the picture line by line through
 * it and drops it (the mode's stop); main.c's radio loop (gen_tx_poll)
 * ends it. */
#ifndef SSTV_TX_H
#define SSTV_TX_H

#include <stdint.h>

#define SSTV_TX_ASK_S  118              /* the longest offered (Martin M1, 115.2 s), radio.c's tail and a margin */
#define SSTV_TX_RATE   24000            /* the FREQ path's rate */

struct sstv_tx_mode {
    uint8_t code;                       /* the library's mode code (shackbox_sstv.h) */
    uint8_t seconds;                    /* a whole picture, as the library says (tests/test_sstv_tx.c) */
    const char *name;
};

#define SSTV_TX_MODES 7
extern const struct sstv_tx_mode sstv_tx_modes[SSTV_TX_MODES];

/* the gui task. One picture in sstv_tx_modes[@choice] at @hz, @radio_mode:
 * TXG_OK (asked for; sstv_tx_poll says how it went), or why not, nothing
 * asked, nothing lent:
 *   TXG_TX_OFF       Transmit OFF (first)
 *   TXG_NO_MODE      not USB
 *   SSTV_TX_NO_PICTURE  no picture to lend: none on the page, one coming
 *                    in, or the card reading one
 *   GEN_TX_BUSY      it, or another transmission, on or asked
 *   TXG_LOCKED, TXG_NO_OPERATOR  gen_tx_arm's
 *   ... and gen_tx_start's (gen_tx.h) */
enum { SSTV_TX_NO_PICTURE = 100 };
int sstv_tx_send(int choice, uint32_t hz, int radio_mode);
/* the gui task, often: the end seen, the picture given back; 1 once with
 * the transmission's gen_tx_result in *@result when one ended */
int sstv_tx_poll(int *result);
void sstv_tx_stop(void);                /* any task: gen_tx ends it at its next poll */
int sstv_tx_on_air(void);               /* sent and not yet seen over by sstv_tx_poll */
int sstv_tx_locked(void);
/* 1 if sstv_tx_send keys in radio mode @mode: USB only (receive works in
 * LSB and FM too), so the page says "USB only" before picking (#109 A8) */
int sstv_tx_mode_ok(int mode);
int sstv_tx_choice(void);               /* the mode the last send used (or the first) */

#endif
