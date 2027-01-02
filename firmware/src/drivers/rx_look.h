/* The receiver's readings dated, for the scans (app/scan_look.h): how long
 * after the receiver was really on a channel the DSP was asked for each
 * S-meter word. Pure logic, no hardware (tests/test_scan_fast.c); radio.c
 * steps it at every poll while it receives, and nothing here tunes, or
 * changes what the receiver does.
 *
 * A retune is two steps: radio.c tells the DSP (radio.hz is the new channel
 * from then on), then the gui task sends the whole frequency to the
 * sub-CPU, which moves the LO and the FPGA's receiver (radio_sub_apply).
 * Only after the second is the receiver there. The DSP makes its word when
 * it is polled; a word that came late lies in its output until the next
 * turn. So a reading is dated by the last poll sent before it was read: it
 * was measured then or later, never earlier. */
#ifndef RX_LOOK_H
#define RX_LOOK_H

#include <stdint.h>

/* a reading, as radio_look_get() gives the last one */
struct radio_look {
    uint32_t n;                         /* readings so far: a new number is a new reading; 0 none yet */
    uint32_t hz;                        /* the channel shown (radio.hz) and the mode it is of */
    int mode;
    int there_ms;                       /* the receiver was there this long when the DSP was asked; -1 not there yet */
    int sent_ms;                        /* the frequency went to the sub-CPU this long after radio.hz changed; -1 not yet */
    int jump;                           /* the band or the mode changed on the way here (or it transmitted) */
    int locked;                         /* the LO said so, or is not used (below 25 MHz) */
    int quiet, smeter;                  /* radio.h's; quiet: radio_sql_reading(mode) */
};

#define RX_LOOK_GAP_MS 500              /* no turn for so long: as if just tuned (a slow screen alone takes some 100 ms) */
#define RX_LOOK_LONG_MS 10000           /* there_ms goes no further */

/* where the receiver is, at a turn of radio_poll(); times in ticks() */
struct rx_look_at {
    uint32_t now;
    uint32_t hz;                        /* the receiver's own frequency (RIT and all) */
    int mode, band;
    int sent;                           /* the sub-CPU has it */
    uint32_t sent_at;                   /* ... since */
};

struct rx_look {
    uint32_t hz, from, at, ran;         /* from: radio.hz changed; at: the receiver there */
    int mode, band;
    int8_t known, jump, there, late;    /* late: there for RX_LOOK_LONG_MS */
    int sent_ms;
};

void rx_look_turn(struct rx_look *l, const struct rx_look_at *a);      /* each turn, before the DSP is asked */
/* how long the receiver was there at ticks() @asked, ms; -1 not yet */
int rx_look_there(const struct rx_look *l, uint32_t asked);

#endif
