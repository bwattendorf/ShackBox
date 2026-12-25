/* PACKET receive on the radio (packet_rx.c): the flat FM discriminator at
 * 24 kHz, taken by a listener in the kit's discriminator task (apps/kit/
 * kit_disc.h) and fed to shackbox-modes' decoders —
 *   1200 baud: shackbox_pktmon.h (one AFSK demodulator feeding plain AX.25,
 *              FX.25 and IL2P at once);
 *   9600 baud: shackbox_g3ruh.h (G3RUH FSK).
 * Each frame is added to the monitor model (packet_mon.h) for the MON and
 * LINKS views. While the listener is set every keying is refused
 * (tx_guard TXG_RX_PAGE): receive only, nothing here keys or transmits.
 *
 * 9600 NEEDS A WIDE DISCRIMINATOR that Open705's FM path does not give yet
 * (shackbox_g3ruh.h); it is wired but will decode nothing until that DSP
 * work is done. 1200 works on the 12.5 kHz discriminator the page tunes.
 *
 * The decoders and the monitor model are touched only on the kit's
 * discriminator task (push and read together); the gui task reads the model
 * through the copying accessors here, under a short critical section. */
#ifndef PACKET_RX_H
#define PACKET_RX_H

#include <stdint.h>
#include "packet_mon.h"

#define PKT_BAUD_1200 0
#define PKT_BAUD_9600 1

struct pkt_rx_status {
    int run;                /* the listener is set */
    int no_mem;             /* the discriminator task could not be made */
    int baud;               /* PKT_BAUD_1200 or PKT_BAUD_9600 */
    uint32_t frames;        /* frames shown */
    uint32_t ax25, fx25, il2p, g3ruh; /* by kind */
    uint32_t corrected;     /* bytes repaired (FX.25, IL2P) */
    uint32_t dropped;       /* frames lost to the monitor's full queue */
    uint32_t samples;       /* discriminator samples taken */
    uint32_t lost;          /* samples dropped (the kit's ring full) */
    int g3ruh_dcd;          /* 1 while the 9600 eye is open */
    uint32_t seq;           /* changes when the model does */
};

/* the gui task: 1 sets the listener (starting the task the first time) and
 * tunes the radio; 0 lets it go (keying allowed again). 0, or -1 no room. */
int pkt_rx_want(int on);
void pkt_rx_status(struct pkt_rx_status *s);

/* the gui task: the MON list after the filter, newest first */
int pkt_rx_count(void);
int pkt_rx_get(int i, struct pkt_line *out);        /* 0, or -1 no such */
/* the gui task: the LINKS list, most-recently-heard first */
int pkt_rx_sess_count(void);
int pkt_rx_sess_get(int i, struct pkt_sess *out);   /* 0, or -1 no such */

void pkt_rx_set_filter(const char *f);
void pkt_rx_baud(int baud);                         /* PKT_BAUD_1200 / _9600 */
void pkt_rx_clear(void);                            /* empty the model */
uint32_t pkt_rx_seq(void);
void pkt_rx_poll(void);                             /* the gui tick: age the links */

/* the kit's discriminator task, by a pointer (pages.mk PACKET_DISC) */
void pkt_rx_start(void);                            /* rx_start: the decoders reset */
void pkt_rx_samples(const int16_t *x, int n);       /* the discriminator in */

#endif
