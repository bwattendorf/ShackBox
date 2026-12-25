/* CUBESAT.BIN's receiver glue (cubesat_rx.c): the kit's receive audio
 * (16 kHz, the main receiver, kit_radio.h kit_rx_audio) into a ring, read
 * by a task of its own ("cubesat") and pushed to shackbox-modes' 1200 bit/s
 * BPSK satellite telemetry receiver (include/shackbox_bpsk1200.h). AX.25
 * frames with a good FCS come out as TNC2 text, kept for the screen
 * (cubesat_data.h) and, while SAVE is on, appended to the card.
 *
 * The satellite list (\IC-705\SAT\SATS.TXT, the SAT app's file) and the
 * app's settings (\SHACKBOX\CONFIG\CUBESAT.TXT) are read by the remote
 * task; a pick from the list tunes the main receiver in USB so the BPSK
 * carrier sits at the audio centre.
 *
 * Receive only: nothing here keys the radio, turns Transmit on or sets a
 * power; there is no transmit code at all. One decode task, one radio-task
 * writer, the gui task and the remote task; the shared state is read and
 * written under a critical section. */
#ifndef CUBESAT_RX_H
#define CUBESAT_RX_H

#include <stdint.h>
#include "cubesat_data.h"
#include "shackbox_bpsk1200.h"

struct cubesat_status {
    int run;                            /* the decode task is going */
    int bad;                            /* the decoder refused the rate (should not happen) */
    int locked;                         /* the carrier loop holds the carrier */
    int32_t offset_dhz;                 /* the carrier's offset from the centre, tenths of a Hz */
    struct sbx_bpsk1200_counts counts;  /* symbols, frames, dropped, locks */
    int centre_hz;                      /* the audio centre in use */
    int scrambled;                      /* G3RUH on */
    int loop_bw;                        /* the carrier loop bandwidth, Hz */
    int save;                           /* frames kept to the card */
    int n;                              /* frames kept for the screen */
    uint32_t seq;                       /* bumps when the list, a setting or the card state changes */
    uint32_t lost;                      /* receive audio dropped: the task fell behind, samples */
    uint32_t us_per_s;                  /* the decoder's time for the last second of audio, us */
    uint32_t stack_free;                /* the task's stack never used, bytes */
    uint32_t written, card_lost;        /* records appended, and dropped */
    int error;                          /* the last card job's E_ code, 0 fine */
    int sats_state;                     /* 0 not read, 1 read, -1 no file, -2 no card */
    int sat_count;                      /* satellites loaded from SATS.TXT */
    char tuned[CUBE_NAME];              /* the satellite tuned from the list, "" none */
};

/* the radio task: one 16 kHz sample of the main receiver's audio */
void cubesat_rx_sample(int16_t s);

/* app_def.start: make the decode task (0, or -1 if there is no room) */
int cubesat_rx_start(void);
/* app_def.leaving (remote task) and the page closing (gui task): stop the
 * audio feed, nothing keyed */
void cubesat_rx_stop(void);

void cubesat_rx_status(struct cubesat_status *s);
/* frame @i (0 the newest .. n - 1) into @out; 0, or -1 if there is no such */
int cubesat_rx_frame(int i, struct cube_frame *out);
void cubesat_rx_clear(void);            /* forget the frames on the screen */

/* the operator's settings (the gui task): applied by the decode task, and
 * saved to CUBESAT.TXT by the remote task */
void cubesat_rx_set_centre(int hz);
void cubesat_rx_set_scrambled(int on);
void cubesat_rx_set_loop_bw(int hz);
void cubesat_rx_set_save(int on);
/* the name shown with new frames and in their card records ("" none) */
void cubesat_rx_set_tuned(const char *sat);

/* the satellite list the remote task read, copied out for the gui task */
void cubesat_rx_sats(struct cube_sat_list *out);

/* the remote task, the card's owner */
void cubesat_rx_card_ready(void);       /* read CUBESAT.TXT and SATS.TXT */
void cubesat_rx_card_poll(void);        /* write the frame queue; save CUBESAT.TXT when changed */
int cubesat_rx_card_busy(void);         /* records still on their way to the card */

#endif
