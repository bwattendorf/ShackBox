/* SELCAL receive (selcal_rx.c): the airband SELCAL tone decoder
 * (shackbox_selcal.h, crates/selcal) wrapped in a card app's own task.
 * The main receiver's AM audio (16 kHz, kit_radio.h) goes into a short
 * ring; the task drains it into the decoder and takes each decoded
 * four-character code, keeps the newest ones and raises an alert when one
 * matches the chosen code (the "target").
 *
 * Receive only: nothing here keys the radio, asks gen_tx or tx_guard, or
 * connects anywhere. SELCAL is on the "never transmit" list with ACARS,
 * NAVTEX and AIS. The host test (tests/test_selcal_rx.c) feeds a
 * synthetic burst and checks a decode and the target alert, and that the
 * transmit gate is never asked. */
#ifndef SELCAL_RX_H
#define SELCAL_RX_H

#include <stdint.h>
#include "shackbox_selcal.h"

#define SELCAL_HEARD_N 16               /* the newest codes kept */
#define SELCAL_TONES_DEFAULT 16         /* SELCAL-16 until SELCAL.TXT or the key says otherwise */

/* a code heard, newest first (selcal_rx_get) */
struct selcal_heard {
    char code[5];                       /* the four designation characters then a NUL */
    uint8_t tones[4];                   /* tone indices, same order as code */
    uint8_t is_target;                  /* 1 if it matched the alert target */
    uint32_t seq;                       /* the decoder's count at that code */
};

struct selcal_rx_status {
    int run;                            /* -1 the decoder refused, 0 starting, 1 running */
    int tones;                          /* 16 or 32: the alphabet in use */
    int have_target;                    /* 1 if an alert code is set */
    char target[5];                     /* the alert code (NUL-terminated), "" if none */
    struct sbx_selcal_counts counts;    /* pulses, codes, targets, lost (queue full) */
    int n;                              /* codes in the heard list */
    uint32_t alert_seq;                 /* bumped each time a target code is heard */
    char last_target[5];                /* the last code that matched the target */
    uint32_t lost;                      /* receive-audio samples dropped (ring overrun) */
    uint32_t stack_free;                /* bytes of the task's stack never used */
    uint32_t us_per_s;                  /* microseconds of work a second of audio */
};

/* the radio task: one sample of the main receiver's audio into the ring */
void selcal_rx_sample(int16_t s);
/* before the scheduler (app start): make the decoder's task */
void selcal_rx_start(void);
/* going back (leaving): stop the audio feed and the task */
void selcal_rx_stop(void);

/* set the alert target to the four characters at @code4 (exactly four
 * read, not NUL-terminated), or clear it when @have is 0; applied by the
 * task. Any task. */
void selcal_rx_set_target(const char *code4, int have);
/* use SELCAL-16 (@tones 16) or SELCAL-32 (@tones 32): the task re-inits
 * the decoder (the heard list is cleared). Any task. */
void selcal_rx_set_tones(int tones);
/* forget the heard list (the task does it). Any task. */
void selcal_rx_clear(void);

void selcal_rx_status(struct selcal_rx_status *out);
/* 1 and the @i'th newest heard code into @out (0 the newest), or 0: none */
int selcal_rx_get(int i, struct selcal_heard *out);

#endif
