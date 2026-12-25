/* WWV.BIN's work with no screen and no radio in it, so the PC can test it
 * (tests/test_wwv_app.c): the kit's 16 kHz receive audio (AM) into a ring,
 * then pushed to shackbox-modes' WWV/WWVH 100 Hz time-code decoder
 * (include/shackbox_wwv.h, linked from libshackbox_modes.a) and the decoded
 * frames taken. Receive only: nothing here keys or transmits, and there is
 * no transmit code to key (tests/test_wwv_app.c checks tx_guard is never
 * asked).
 *
 * One writer of the ring (the radio task, wwv_rx_sample), one reader (the
 * gui task, wwv_rx_pump from the page's update): the only thing shared
 * across tasks is the ring and its volatile count. The decoder's own state
 * is the library's static; every sbx_wwv_* call is made from the gui task
 * (wwv_rx_pump), so they never run at once. The status is written by the
 * gui task (in the pump) and read by the gui task for the page and by the
 * remote task for the console word: a torn read there only mixes a line of
 * the display for one pass, never a wrong clock set (nothing is set). */
#ifndef WWV_RX_H
#define WWV_RX_H

#include <stdint.h>
#include "shackbox_wwv.h"

#define WWV_RING 8192u                  /* 0.5 s of the 16 kHz feed (a power of two) */

struct wwv_rx_status {
    int running;                        /* the decoder is on */
    int rate;                           /* the audio rate it was started with, Hz */
    int bad;                            /* the decoder refused the rate */
    int state;                          /* sbx_wwv_rx_state()'s bits (SBX_WWV_*) */
    int have;                           /* a frame has been decoded at least once */
    struct sbx_wwv_time last;           /* the newest decoded frame */
    int live;                           /* last is trusted (agree >= 2): a ref is held */
    uint32_t ref_ms;                    /* local ms at the top of last's minute (for a live clock) */
    uint32_t last_ms;                   /* local ms when last was taken */
    uint32_t frames;                    /* frames decoded since the start */
    uint32_t pushed;                    /* audio samples pushed to the decoder */
    uint32_t lost;                      /* samples dropped to a ring overrun */
};

/* the radio task: one sample of the receive audio (quick: a ring write) */
void wwv_rx_sample(int16_t s);
/* the gui task: start the decoder at @rate_hz; 0, or -1 (rate refused:
 * status bad). The ring is set to read from now. */
int wwv_rx_start(int rate_hz);
/* the gui task: stop the decoder (nothing more is pushed or taken) */
void wwv_rx_stop(void);
/* the gui task: forget everything decoded so far, keep running (after a
 * retune to another WWV frequency) */
void wwv_rx_reset(void);
/* the gui task: drain the ring into the decoder and take the frames it
 * has, @now_ms the gui task's millisecond clock (for the live clock's
 * reference). Does nothing until started. */
void wwv_rx_pump(uint32_t now_ms);
/* any task: the status now (a plain copy; see the note above) */
void wwv_rx_status(struct wwv_rx_status *out);

#endif
