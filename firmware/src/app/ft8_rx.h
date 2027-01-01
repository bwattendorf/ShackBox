/* FT8 receive on the radio (ft8_rx.c): the receive audio (the DSP's 16 kHz
 * remote-audio feed, scope_rx.h) cut into 15 s UTC slots (FT4: 7.5 s
 * cycles, shackbox_ft4.h; JT65: UTC minutes, shackbox_jt65.h; the page's
 * mode, ft8_rx_set_mode) and decoded by
 * shackbox-modes' FT8 receiver (include/shackbox_ft8.h, linked from
 * libshackbox_modes.a) in a task of its own, "ft8", one over the idle task.
 *
 * The decoder's memory is the receivers' shared work area
 * (include/shackbox_rxmode.h): the task claims it when turned on and lets
 * it go when turned off; while WSPR holds it, FT8 waits (FT8_RX_BUSY).
 *
 * Turned on by the FT8 page while it is open; with it closed, by FT8 in
 * background (SET > Function, ft8_bg.h) on TUNE's dials, which gives the
 * work area up to WSPR and never tells the contact's sequencer (ft8_tx.h)
 * what it heard.
 *
 * While the OLIVIA page is open the task runs Olivia's receiver instead
 * (olivia_rx.h): FT8 of every kind gives way until it closes.
 *
 * The time is the GPS's: without it nothing is decoded. The audio is what
 * the speaker gets before its volume, so the squelch must be open (SQL 0
 * in SSB). Receive only. */
#ifndef FT8_RX_H
#define FT8_RX_H

#include <stdint.h>
#include "ft8_slot.h"

void ft8_rx_init(void);                 /* the task, once, from main */
void ft8_rx_sample(int16_t s);          /* the radio task: a sample of the feed */
void ft8_rx_on(int on);                 /* the page: decode from the next slot; or stop */
/* Scout (scout_run.h): FT8 decoded for it from the next slot, the page
 * closed, FT8 in background held off meanwhile; 0 stop. Its decodes go to
 * the list as any (ft8_rx_line), never to the contact's sequencer. */
void ft8_rx_scout(int on);
int ft8_rx_background(void);            /* 1: FT8 in background running (the page closed) */
/* FT4 (7.5 s cycles, shackbox_ft4.h; CQ and answer as FT8, ft8_tx.h) instead of FT8, from the
 * next cycle; 0 FT8 again. Kept while the page is closed. */
void ft8_rx_set_ft4(int on);
int ft8_rx_ft4(void);                   /* the mode asked for: 1 FT4 */
/* The page's mode (enum ft8_mode, ft8_slot.h): FT8, FT4, or JT65 (JT65A,
 * 60 s periods, decoded 52 s in; the page only: FT8 in background and
 * Scout stay FT8 or FT4), from the next period. Kept while the page is
 * closed. Anything else: FT8. */
void ft8_rx_set_mode(int mode);
int ft8_rx_mode(void);

enum ft8_rx_state { FT8_RX_OFF, FT8_RX_BUSY, FT8_RX_NO_TIME, FT8_RX_WAITING, FT8_RX_LISTENING, FT8_RX_DECODING };

struct ft8_rx_status {
    enum ft8_rx_state state;
    uint32_t slot_s;                    /* the slot listened to (or the last), UTC s of the day */
    int last_n;                         /* decodes in the last slot; -1 none yet */
    uint32_t last_ms;                   /* how long the last slot took to decode */
    uint32_t slots, lost;               /* slots decoded; slots dropped (the audio overran) */
    uint32_t stack_free;                /* the task's stack never used, bytes */
    int mode;                           /* the mode running: FT8_M_* */
};

void ft8_rx_status(struct ft8_rx_status *out);
/* UTC ms of the day for the slots (FT8, FT4, JT65, WSPR, Scout), by the one
 * rule for what must be on time (rtos/ontime.h): the GPS's, else a PC's time
 * given over USB while it is fresh; -1 not known */
int32_t ft8_rx_utc_ms(void);
/* the newest @n samples of the 16 kHz feed, oldest first (the waterfall) */
void ft8_rx_audio(int16_t *out, int n);
/* The feed as it came, its last 16 s: sample i (of ft8_rx_ring_w() written
 * so far, every one from the start) is ft8_rx_ring()[i % FT8_RX_RING_N].
 * WSPR (wspr_rx.c) reads its slots from here too: one copy of the feed in
 * RAM, not two (256 kB). */
#define FT8_RX_RING_N (1u << 18)
uint32_t ft8_rx_ring_w(void);
const int16_t *ft8_rx_ring(void);
uint32_t ft8_rx_seq(void);              /* decodes so far (ft8_slot.h's lines) */
int ft8_rx_line(uint32_t i, struct ft8_line *out);   /* decode @i: 0, or -1 */

#endif
