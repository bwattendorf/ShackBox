/* FT8 transmit (ft8_tx.c): calling CQ and answering, one contact at a
 * time, with shackbox-modes' contact sequencer (include/shackbox_ft8q.h)
 * and its transmitter (shackbox_ft8.h), on the shared transmit path
 * (gen_tx.h: its FREQ carrier, run by the voc task).
 *
 * NOT BENCH-TESTED. Locked by GEN_TX_BENCH_FT8 (gen_tx.h) until the bench
 * check in docs/TX_STATUS.md; the USB console's "ft8 unlock" (or "gen_tx
 * unlock ft8") unlocks it for that check, not saved. Check power, the
 * tones and the spectrum at low power into a dummy load before it goes
 * on an antenna.
 *
 * How it sends: CQ or an answer (the operator's touch) arms FT8 for the
 * contact (gen_tx_arm); the contact's end disarms it. In USB only, the
 * SHARC uses the digital modes' modulator (gen_tx: radio_tx_digital, the
 * 74 word), which puts the carrier at the dial plus the transmitter's
 * frequency, Gaussian-smoothed tones 6.25 Hz apart from the TX offset:
 * the same signal USB with those audio tones makes. gen_tx_start() asks
 * 0.4 s into our slot (TXG_SRC_FT8's limits) and gen_tx lets go once the
 * 79 symbols are out. A start refused, or a transmission refused or cut
 * by radio.c, ends the contact.
 *
 * Who does what: the gui task asks (CQ, answer, stop) and keys at the
 * slot's start (ft8_tx_poll, often); the ft8 task (ft8_rx.c) runs the
 * sequencer: the requests, then each slot's decodes (ft8_tx_heard), and
 * says what to send in which slot. */
#ifndef FT8_TX_H
#define FT8_TX_H

#include <stdint.h>
#include "ft8_slot.h"

#define FT8_CALL_MAX  11
#define FT8_TX_HZ_DEF 1500              /* the TX offset: the lowest tone's audio Hz */

/* the gui task */
int ft8_tx_cq(void);                    /* the page's mode (ft8_rx_mode): 0; -1 locked or no call set (a note says) */
int ft8_tx_answer(const struct ft8_line *l);    /* in its mode, which must be the page's */
void ft8_tx_stop(void);                 /* the contact dropped, the transmitter off */
void ft8_tx_poll(void);                 /* often: keys and lets go the transmitter */
int ft8_tx_locked(void);                /* the page's mode's lock */
int ft8_tx_offset(void);                /* Hz */
void ft8_tx_set_offset(int hz);         /* 300..2600 */

/* the CQ slot the operator chose (mode_cfg.h MODE_FT8_SLOT_*): 0 auto (the
 * next slot to come, as before), 1 even, 2 odd. Shapes only a CQ the
 * operator starts; answering always takes the turn opposite the station
 * answered. */
#define FT8_CQ_SLOT_AUTO 0
#define FT8_CQ_SLOT_EVEN 1
#define FT8_CQ_SLOT_ODD  2
int ft8_tx_slot(void);
void ft8_tx_set_slot(int slot);         /* out of range: auto */
/* how many times a CQ repeats unanswered before it stops. 1..FT8_CQ_TRIES_DEF:
 * only fewer than the library's 5, never more than tx_guard's FT8 try limit. */
#define FT8_CQ_TRIES_DEF 5
int ft8_tx_tries(void);
void ft8_tx_set_tries(int n);           /* out of range: the default */
/* a line for the page: what it is doing ("TX locked", "CQ W1ABC FN42 in
 * 41:15", "sending R-07") */
void ft8_tx_status(char *out, int size);
int ft8_tx_on_air(void);                /* transmitting now */
int ft8_tx_mode(void);                  /* the contact's mode (the last's): FT8_M_* */

/* the ft8 task */
void ft8_tx_work(void);                 /* the gui's requests to the sequencer */
int ft8_tx_hurry(void);                 /* a contact on: decode early (FT8 13.2 s, FT4 5.8 s) */
int ft8_tx_ours(uint32_t slot_s);       /* the slot is one we send in: no decode */
/* the decodes of slot @slot_s (not ours), each in turn, then done */
void ft8_tx_heard(const char *text, int snr_db);
void ft8_tx_heard_done(uint32_t slot_s);

/* @in, the sequencer's FT8 text, as JT65 sends it, into @out (@size
 * bytes): a report (+NN, -NN, R+NN, R-NN) clamped to -01..-30, the only
 * ones JT65 has; RR73 as RRR; the rest as it is. 0, or -1: it does not
 * fit. sbx_jt65_check then says whether JT65 can carry it. */
int ft8_tx_jt65_text(const char *in, char *out, int size);

/* the console: "ft8 [call CALL|grid GRID|unlock|lock|offset HZ]" */
int ft8_cmd(int argc, char **argv);

#endif
