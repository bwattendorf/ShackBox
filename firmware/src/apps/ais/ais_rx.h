/* AIS receive (MENU > DIGITAL > AIS, ais_ui.c): ships' position and
 * voyage messages on 161.975 MHz (A) or 162.025 MHz (B). RECEIVE ONLY.
 *
 * A listener on the discriminator (voc_link_listen, voc_cmd.h: while it is
 * set every keying is refused) copies the 24 kHz samples into a ring; a
 * task of its own feeds shackbox-modes' AIS decoder (shackbox_ais.h) and
 * keeps the ships (ais_msg.h's table). With SAVE on, each message's
 * !AIVDM sentences are appended to \SHACKBOX\AIS\AIS.TXT (else
 * \IC-705\AIS) by the remote task's poll, AIS1.TXT the older part past
 * 256 KB.
 *
 * AIS is 9600 bit/s GMSK in a 25 kHz channel; the digital modes' receive
 * path gives a 12.5 kHz channel, so only strong, near signals can be
 * expected until the DSP has a wide channel (docs/AIS.md).
 *
 * The ring, the table and the card's queue are one heap block lent while
 * the page is open (page_mem_take), given back when it closes, after the
 * card has had the sentences still queued. */
#ifndef AIS_RX_H
#define AIS_RX_H

#include <stdint.h>
#include "ais_msg.h"

#define AIS_RATE  24000                 /* the discriminator's rate (voc_cmd.c's link) */
#define AIS_RING  8192                  /* samples: a third of a second */
#define AIS_BLK   480                   /* to the decoder at a time: 20 ms */
#define AIS_QUEUE 2048                  /* the card's queue: about 25 messages */

struct ais_rx_status {
    int run;                            /* the task is going */
    int no_mem;                         /* not started: no heap room */
    int bad;                            /* the decoder refused the rate */
    int save;                           /* append to the card */
    int chan;                           /* 'A' or 'B': the sentences' channel */
    int n;                              /* ships kept */
    uint32_t heard;                     /* messages heard */
    struct sbx_ais_counts counts;
    uint32_t seq;                       /* changes with anything above */
    uint32_t samples, lost;             /* discriminator samples taken, dropped (the task behind) */
    uint32_t us_per_s;                  /* the decoder's time a second of samples */
    uint32_t stack_free;                /* bytes of the task's stack never used */
    uint32_t written, card_lost;        /* messages written to the card, lost (no card, full queue) */
    int error;                          /* the card's last error, 0 none */
};

/* 0 started (or stopped), -1 no heap room (said in the status) */
int ais_rx_want(int on);
void ais_rx_status(struct ais_rx_status *s);
/* the @i-th ship, newest first: 0, or -1 none */
int ais_rx_get(int i, struct ais_ship *s);
/* the clock ships are heard on: seconds */
uint32_t ais_rx_now(void);
void ais_rx_save(int on);
void ais_rx_chan(int ch);               /* 'A' or 'B' */
/* the remote task (main.c's card_poll): queued sentences to the card */
void ais_rx_poll(void);
int ais_rx_busy(void);                   /* any task: the card still has some to write */

/* the listener's: samples to the ring (the vocoders' task) */
void ais_rx_samples(const int16_t *x, int n);
/* a message as the task hands it on (for the host tests too) */
void ais_rx_heard(const struct sbx_ais_msg *m, const char *nmea);

#endif
