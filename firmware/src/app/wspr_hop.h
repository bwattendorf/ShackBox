/* WSPR band hopping (DIGITAL > WSPR's HOP key): the receiver moves to the
 * next ticked band between two WSPR slots, so one page listens on several
 * bands in turn, and counts what it heard on each.
 *
 * This file is the pure part (wspr_hop.c): no RTOS, no radio, no LVGL; the
 * host test (tests/test_wspr_hop.c) runs it against a made-up clock. The
 * page (wspr_ui.c) feeds it the UTC, tunes where it says and gives it the
 * spots.
 *
 * Timing. A WSPR signal starts 1 s into an even minute and lasts 110.6 s,
 * so the band is changed from WSPR_HOP_MS into a slot to its end: never
 * while signals are on the air, and before wspr_rx.c joins the next slot
 * (it notes the dial there, so each spot carries its own band). A window
 * missed (the page busy, the radio transmitting) leaves the radio where it
 * is for one more slot.
 *
 * Which band is by the clock, not by the last one: slot number (from 00:00
 * UTC) modulo the bands ticked. So with all ten HF bands ticked 160 m is
 * always minutes 00, 20 and 40, 80 m two minutes later and so on, and two
 * radios with the same ticks listen together.
 *
 * Receive only: nothing here asks for transmit. */
#ifndef WSPR_HOP_H
#define WSPR_HOP_H

#include <stdint.h>
#include "wspr_slot.h"

#define WSPR_HOP_BANDS    13
#define WSPR_HOP_ALL      ((1u << WSPR_HOP_BANDS) - 1u)
#define WSPR_HOP_DEF      0x07FEu       /* 160 to 10 m, the ten HF bands */
#define WSPR_HOP_MS       115500        /* into a slot: the band may be changed from here on */
#define WSPR_HOP_MOVED_MS 3000          /* the radio elsewhere this long after a hop: tuned away */
#define WSPR_DAY_SLOTS    (86400000 / WSPR_SLOT_MS)

struct wspr_hop_band {
    uint16_t spots;                     /* heard since HOP was started */
    int32_t far_km;                     /* the farthest; 0 none */
};

struct wspr_hop {
    uint16_t ticked;                    /* bit i: band i */
    uint8_t on;
    int8_t band;                        /* the band tuned to; -1 not hopped yet */
    int16_t slot;                       /* the last slot planned (of the day); -1 none */
    uint32_t want_hz, tuned_ms;         /* where the last hop went, and when; 0 none yet */
    uint32_t saved_hz;                  /* the radio before the first hop, given back at the stop */
    int saved_mode;
    struct wspr_hop_band b[WSPR_HOP_BANDS];
};

/* the bands: the WSPR dial frequency (USB) and the name ("20m") */
uint32_t wspr_hop_hz(int i);
const char *wspr_hop_name(int i);
int wspr_hop_band_of(uint32_t dial_hz); /* the band whose dial this is; -1 none */
/* 60 m has two: 5287.2 kHz (HOP's, the older) and this one, inside
 * 5351.5-5366.5 kHz: the page's TUNE in Canada's transmit plan */
#define WSPR_60M_HZ 5364700u

/* the settings' two bytes <-> the ticks: 0 (every older file) is the
 * default, bits past the bands and an empty set read as the default */
uint16_t wspr_hop_from_saved(uint16_t saved);
uint16_t wspr_hop_to_saved(uint16_t ticked);

/* tick or untick band @i: 0; -1 no such band, or the last one ticked */
int wspr_hop_tick(struct wspr_hop *h, int i);
/* on: the counts cleared; the first hop comes at the end of this slot */
void wspr_hop_start(struct wspr_hop *h);
/* the band of slot @slot of the day by the ticks */
int wspr_hop_pick(const struct wspr_hop *h, int slot);
/* the next slot's band and the seconds to its start; -1 off or no time */
int wspr_hop_next(const struct wspr_hop *h, int32_t utc_ms, int *secs);
/* Often: 1 and *@hz, tune there now (USB); else 0. @hz_now, @mode_now:
 * the radio, kept before the first hop. @hold: the radio is transmitting
 * or about to (stay). */
int wspr_hop_poll(struct wspr_hop *h, int32_t utc_ms, uint32_t now_ms, int hold, uint32_t hz_now, int mode_now,
                  uint32_t *hz);
/* 1: the radio is not where the last hop put it: somebody tuned it */
int wspr_hop_moved(const struct wspr_hop *h, uint32_t hz_now, int usb, uint32_t now_ms);
/* off. 1 with the frequency and mode of before the first hop in *@hz,
 * *@mode; 0 nothing to give back (never hopped, or @tuned_away) */
int wspr_hop_stop(struct wspr_hop *h, int tuned_away, uint32_t *hz, int *mode);
/* a spot heard while on: counted on its own band (its dial) */
void wspr_hop_heard(struct wspr_hop *h, const struct wspr_spot *x);

#endif
