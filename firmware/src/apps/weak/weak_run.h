/* JT9.BIN's work (weak_run.c; docs/APPS.md, MANUAL "JT9"): shackbox-
 * modes' slotted weak-signal receivers, one at a time. With the default
 * flags only JT9 is offered and built: MSK144 and FST4W here are
 * ShackBox's own codes, which decode no real on-air signal, so they are
 * compiled out unless WEAK_OWN_CODES is 1 (kept for the day a compatible
 * code from a citable source replaces them; Bruce, 2026-12-24). With it,
 * the mode is chosen as FT8's page chooses it:
 *
 *   MSK144  15 s slots (meteor scatter): the slot kept (180,000 samples),
 *           decoded at its end (sbx_msk144_decode);
 *   JT9     60 s slots: the receiver in the library's shared work area
 *           (sbx_rxmode_claim), fed as the audio comes, finished at the
 *           slot's end (sbx_jt9_*);
 *   FST4W   120 s slots on the even minutes (FST4W-120): fed as the audio
 *           comes, finished at the slot's end (sbx_fst4w_*).
 *
 * MSK144 and FST4W here are ShackBox's own codes, built to the published
 * shapes: NOT compatible with WSJT-X's (they decode only ShackBox's own
 * encoding). JT9 is the real JT9.
 *
 * The app's task says where each slot begins (weak_run_begin) and ends
 * (weak_run_end, which decodes: seconds on the radio); the 12 kHz audio
 * between goes to weak_run_audio. A slot begun late (the app started in
 * the middle of one) is not decoded: the next whole one is waited for.
 * JT9's minute is decoded from its second 53 on (its signal is over by 50),
 * so that the operator can answer in the next one.
 * Nothing here keys, or makes transmit audio (jt9_tx.h does).
 * Pure: the app's task calls it (weak_app.c), the host test too
 * (tests/test_weak_app.c, on the library's PC build). */
#ifndef WEAK_RUN_H
#define WEAK_RUN_H

#include <stdint.h>

#ifndef WEAK_OWN_CODES
#define WEAK_OWN_CODES 0                /* 1: MSK144 and FST4W (our own codes) offered too */
#endif

enum { WEAK_JT9, WEAK_MSK144, WEAK_FST4W, WEAK_MODES };

#define WEAK_RATE       12000
#define WEAK_MSK_SLOT_S 15
#define WEAK_LINES      64              /* decodes kept, newest first */
#define WEAK_TEXT       24

struct weak_line {
    uint32_t slot_utc;                  /* the slot's start, Unix seconds (0 not known) */
    uint8_t mode;                       /* WEAK_* */
    char text[WEAK_TEXT];               /* the message ("K1ABC FN42 37" for FST4W) */
    int16_t snr_db;
    int16_t dt_ds;                      /* start against the mode's nominal, tenths of a second */
    int32_t freq_dhz;                   /* audio Hz x 10 (MSK144: its centre; JT9: the sync tone; FST4W: the lowest tone) */
    uint8_t frames;                     /* MSK144: frames averaged; 0 others */
};

struct weak_status {
    int mode;                           /* WEAK_* */
    int in_slot;                        /* 1 a slot being taken */
    uint32_t slot_utc;                  /* that slot's start */
    uint32_t slot_ms;                   /* audio taken in it */
    uint32_t slots, decodes;            /* slots decoded, messages found */
    int last_n;                         /* messages in the last slot decoded, -1 none yet */
    int busy;                           /* -1 JT9's work area held by another receiver; 0 */
};

/* the receivers' period, seconds */
uint32_t weak_run_period_s(int mode);
/* the mode's short name ("MSK144", "JT9", "FST4W"); "?" */
const char *weak_run_name(int mode);
/* the next mode offered, in the MODE key's order (JT9 alone with the
 * default flags: JT9 again) */
int weak_run_next_mode(int mode);
/* change mode (the slot being taken dropped); 0, or -1 (a mode not
 * offered in this build, or JT9's work area held by another receiver:
 * the mode is left as it was) */
int weak_run_set_mode(int mode);
/* begin a slot that started at @slot_utc (Unix seconds), @late_ms after
 * its start (more than a second late: taken for the clock, not decoded) */
void weak_run_begin(uint32_t slot_utc, uint32_t late_ms);
/* 12 kHz audio for the slot being taken (dropped outside one) */
void weak_run_audio(const int16_t *x, int n);
/* end the slot: decode it (the time it takes: the radio's seconds). The
 * messages found, or -1 (no slot, or one begun late) */
int weak_run_end(void);
/* drop the slot being taken */
void weak_run_abort(void);
/* the app's task, every few tens of ms: UTC now (@utc_ms, 0 not known)
 * and the receive feed's 16 kHz samples written (rx_feed_written): the
 * feed pumped into the slot it belongs to (rx_feed.h, callback
 * weak_run_audio), a slot ended (decoded: weak_run_end) and the next begun
 * at each boundary (JT9's ended at its second 53). 1 when a slot was decoded, 0 */
int weak_run_step(uint64_t utc_ms, uint32_t written);
/* leave: JT9's work area let go */
void weak_run_stop(void);
void weak_run_status(struct weak_status *s);
/* the decodes, newest first: up to @max into @out; how many */
int weak_run_lines(struct weak_line *out, int max);
void weak_run_clear(void);
/* the slot's start (Unix s) of the slot @utc_ms falls in, and *@into_ms
 * the ms since that start */
uint32_t weak_run_slot_of(int mode, uint64_t utc_ms, uint32_t *into_ms);

#endif
