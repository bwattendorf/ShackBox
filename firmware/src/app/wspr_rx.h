/* WSPR receive on the radio (wspr_rx.c): the receive audio (the DSP's
 * 16 kHz remote-audio feed, as FT8's) cut into two-minute UTC slots from
 * each even minute, converted to 12 kHz (wspr_slot.c) and decoded at the
 * slot's end by shackbox-modes' WSPR receiver (include/shackbox_wsprrx.h,
 * MIT, libshackbox_modes.a) in a task of its own, "wspr", one over the idle
 * task, made when the page opens; turned off, it ends (its 40 kB of stack
 * back to the heap) once the decoder's area is let go.
 *
 * The receiver (911 kB) is the receivers' shared work area
 * (include/shackbox_rxmode.h), FT8's and FT4's too: the task claims it when
 * turned on and lets it go when turned off; while FT8 or FT4 holds it,
 * WSPR waits (WSPR_RX_BUSY).
 *
 * The time is the GPS's: without it nothing is decoded. The audio is what
 * the speaker gets before its volume, so the squelch must be open (SQL 0
 * in SSB). Receive only: nothing here transmits.
 *
 * MarsChat (M0NKA's text chat sent as WSPR) comes out of the same slots:
 * the decoder keeps its frames apart from the spots, and each slot's are
 * put together into messages per station (include/shackbox_marschat.h),
 * read here for the page's MarsChat view. */
#ifndef WSPR_RX_H
#define WSPR_RX_H

#include <stdint.h>
#include "shackbox_marschat.h"
#include "wspr_slot.h"

/* The feed is read from FT8's ring of it (ft8_rx_ring, ft8_rx.h), which
 * keeps every sample whether FT8 is on or not */
void wspr_rx_on(int on);                /* decode from the next slot; or stop */
/* 1: turned on (the page open), whether or not the work area is had yet:
 * FT8 in background (ft8_bg.h) gives way to it */
int wspr_rx_wanted(void);

enum wspr_rx_state { WSPR_RX_OFF, WSPR_RX_BUSY, WSPR_RX_NO_TASK, WSPR_RX_NO_TIME, WSPR_RX_WAITING,
                     WSPR_RX_LISTENING, WSPR_RX_DECODING };

struct wspr_rx_status {
    enum wspr_rx_state state;
    uint32_t slot_s;                    /* the slot listened to (or the last), UTC s of the day */
    uint32_t heard_s;                   /* seconds of it in so far */
    int wait_s;                         /* waiting: seconds to the next slot; -1 not known */
    int last_n;                         /* spots in the last slot; -1 none yet */
    int last_mc;                        /* MarsChat frames in it; -1 none yet */
    uint32_t last_ms;                   /* how long the last slot took to decode */
    uint32_t slots, lost;               /* slots decoded; slots missed (the audio overran, a slow decode) */
    uint32_t moved;                     /* slots given up: the radio tuned elsewhere under them */
    uint32_t stack_free;                /* the task's stack never used, bytes */
};

void wspr_rx_status(struct wspr_rx_status *out);
/* the newest @n samples of the 16 kHz feed, oldest first (the waterfall) */
void wspr_rx_audio(int16_t *out, int n);
uint32_t wspr_rx_seq(void);             /* spots so far (wspr_slot.h's ring) */
int wspr_rx_spot(uint32_t i, struct wspr_spot *out);    /* spot @i: 0, or -1 */
/* our locator for the distances: the GPS's (6 characters) with a fix, else
 * the settings' FT8 grid (4); "" none. @g: 7 bytes */
void wspr_rx_grid(char *g);

/* MarsChat: goes up when anything to show changes; message @i, the newest
 * first, and the station labelled @label: 0, or -1 none */
uint32_t wspr_rx_mc_changes(void);
int wspr_rx_mc_msg(int i, struct sbx_marschat_msg *out);
int wspr_rx_mc_station(int label, struct sbx_marschat_station *out);

#endif
