/* Scout (MENU > MAPS > SCOUT): a receive-only band watch. The receiver
 * hops FT8's dial frequencies band by band (ft8_dials(0): one receiver, so
 * one band at a time), stays a few 15 s slots on each, and what the FT8
 * receiver decodes there is put on the CLOCK page's map by the sender's
 * locator, coloured by band, with a summary a band: decodes, the farthest
 * station and when the band was last listened to. A rough picture of which
 * bands are open and to where, offline.
 *
 * This file is the pure part (scout.c): no RTOS, no radio, no LVGL, so the
 * host tests (tests/test_scout.c) run it against a made-up clock. The glue
 * (scout_run.h) feeds it the GPS's UTC, tunes where it says, and gives it
 * the FT8 receiver's decodes.
 *
 * Timing. A slot is FT8's 15 s from the UTC minute. A band's last slot
 * ends with its signals off the air by about 13.2 s (ft8_rx.c); the hop
 * to the next band is made from SCOUT_HOP_MS into it (between that
 * slot's signals and the next slot's), or, when the glue did not run
 * then, up to SCOUT_LATE_MS into the next slot (as the FT8 receiver
 * joins a slot late). Never in the middle of a slot: a slot is either
 * all on one band or not used. Each slot used is recorded with its band
 * (the last SCOUT_HIST), and a decode counts only when its slot is one of
 * them: so a decode that comes out after the hop is still put on the
 * band it was heard on.
 *
 * Receive only: nothing here, nor in scout_run.c, asks for transmit (the
 * host test checks no transmit entry point is called; test_tx_paths.py
 * that none is named). */
#ifndef SCOUT_H
#define SCOUT_H

#include <stdint.h>
#include "ft8_slot.h"

#define SCOUT_BANDS     12              /* room for ft8_dials(0)'s table (11 today) */
#define SCOUT_SLOTS_DEF 2               /* slots a band, by default */
#define SCOUT_SLOTS_MAX 4
#define SCOUT_HOP_MS    14500           /* into a slot: the hop for the next one may be made */
#define SCOUT_LATE_MS   FT8_LATE_MS     /* into a slot: still in time to hop for it */
#define SCOUT_DAY_SLOTS (86400u / 15u)
#define SCOUT_HIST      8               /* the slots used kept with their bands */
#define SCOUT_SPOTS     128             /* the places on the map: a locator a band each */
#define SCOUT_MOVED_MS  3000            /* the radio elsewhere this long after a hop: tuned away */
#define SCOUT_CALL      12
#define SCOUT_GRACE_MS  20000           /* after a stop: the last slot's decodes still taken */

/* why scout_start refused */
enum {
    SCOUT_OK = 0,
    SCOUT_E_RUNNING = -1,               /* already running */
    SCOUT_E_NO_BANDS = -2,              /* every band unticked */
    SCOUT_E_HOTSPOT = -3,               /* the D-STAR hotspot is linked (MENU > DV > DV GW) */
};

/* why the last scan ended */
enum {
    SCOUT_END_NONE,                     /* never ran, or running */
    SCOUT_END_STOP,                     /* STOP */
    SCOUT_END_FT8,                      /* the FT8 or WSPR page took the receiver */
    SCOUT_END_TUNED,                    /* the radio was tuned away (dial, band key, another page) */
};

struct scout_band {
    uint16_t decodes;                   /* this scan */
    uint16_t slots;                     /* slots listened to to their end */
    uint16_t far_km;                    /* the farthest station placed by its locator; 0 none */
    char far_call[SCOUT_CALL];
    uint32_t last_s;                    /* the start of the last of them, UTC s of the day */
};

struct scout_spot {
    uint16_t grid;                      /* the locator's 4 characters as a number (scout_grid_*) */
    uint8_t band;                       /* the band's index in ft8_dials(0) */
    uint8_t n;                          /* decodes from there on that band (to 255) */
};

struct scout {
    /* the operator's choice, kept over scans (not saved) */
    uint16_t ticked;                    /* bit i: band i of ft8_dials(0) */
    uint8_t slots;                      /* slots a band, 1..SCOUT_SLOTS_MAX */
    /* while it runs */
    uint8_t running;
    int8_t band;                        /* the band now, -1 none */
    uint8_t on_band;                    /* slots planned on it since the hop */
    int16_t planned;                    /* the last slot planned (of the day), -1 none */
    uint32_t want_hz;                   /* where it tuned */
    uint32_t tuned_ms;                  /* when (the glue's ms clock) */
    uint32_t stop_ms;                   /* when it stopped (the same clock) */
    uint32_t saved_hz;                  /* the radio before the start, given back at the stop */
    int saved_mode;
    struct {
        int16_t slot;                   /* of the day; -1 none */
        int8_t band;
        uint8_t done;                   /* counted in its band's summary (it ended) */
    } hist[SCOUT_HIST];
    uint8_t hist_at;
    /* the scan: kept after it stops, until the next starts */
    uint8_t have_scan;
    uint8_t end;                        /* SCOUT_END_* */
    int32_t start_s, last_s;            /* UTC s of the day: started, last slot planned; -1 not known */
    struct scout_band b[SCOUT_BANDS];
    struct scout_spot spot[SCOUT_SPOTS];
    uint16_t n_spots, spot_next;        /* full: the oldest written over */
    uint32_t seq;                       /* moves on with every change the screen shows */
};

/* the bands: ft8_dials(0); their number, a band's dial, its name ("20") */
int scout_n_bands(void);
uint32_t scout_band_hz(int i);
const char *scout_band_name(int i);

/* all bands ticked, SCOUT_SLOTS_DEF, nothing run */
void scout_init(struct scout *s);
/* tick or untick band @i: 0; -1 not a band, or the last one ticked */
int scout_tick_band(struct scout *s, int i, int on);
void scout_set_slots(struct scout *s, int n);   /* kept in 1..SCOUT_SLOTS_MAX */

/* Start at UTC @utc_ms of the day (-1 not known), the radio on @hz in
 * @mode (kept to give back), @hotspot linked, the ms clock @now_ms: the
 * last scan cleared, the first ticked band's dial into *@tune_hz (tune
 * there now, in USB). SCOUT_OK, or SCOUT_E_*. */
int scout_start(struct scout *s, int32_t utc_ms, uint32_t hz, int mode, int hotspot, uint32_t now_ms,
                uint32_t *tune_hz);
/* Often (every 100 ms or so): 1 with *@tune_hz when the radio is to hop
 * there now (in USB), else 0. Hops only in the window between slots. */
int scout_poll(struct scout *s, int32_t utc_ms, uint32_t now_ms, uint32_t *tune_hz);
/* 1: the radio is not where Scout put it (@hz, @usb) SCOUT_MOVED_MS after
 * the last hop: someone else tuned it, so Scout should stop without
 * giving the old frequency back */
int scout_moved(const struct scout *s, uint32_t hz, int usb, uint32_t now_ms);
/* Stop (@why SCOUT_END_*), at UTC @utc_ms (-1 not known) and @now_ms. 1
 * with the frequency and mode before the start in *@hz, *@mode when they
 * are to be given back (not when tuned away); 0 otherwise (or not
 * running). The slot under way (and the next, if planned) is dropped from
 * the scan: it did not finish on its band. */
int scout_stop(struct scout *s, int why, int32_t utc_ms, uint32_t now_ms, uint32_t *hz, int *mode);
/* 1: decodes are to be given to scout_heard: while it runs, and for
 * SCOUT_GRACE_MS after the stop (the last slot's still being decoded);
 * not later, so a slot of another day is never taken for the scan's */
int scout_feeding(const struct scout *s, uint32_t now_ms);

/* the band of the slot starting at UTC second @slot_s of the day, if it
 * was one Scout used: its index, else -1 */
int scout_band_at(const struct scout *s, uint32_t slot_s);
/* A decode from the FT8 receiver: counted on its slot's band (an FT4
 * decode, or a slot not Scout's, is not), its sender placed by its
 * locator, the band's farthest from us (@have_me at @me_lat, @me_lon,
 * degrees x 10^6). The band's index, or -1 not taken. */
int scout_heard(struct scout *s, const struct ft8_line *l, int have_me, int32_t me_lat, int32_t me_lon);

/* "FN31" <-> a number; -1 not a 4-character locator */
int scout_grid_code(const char *grid);
void scout_grid_text(int code, char out[5]);
/* where spot @p goes on a map @w x @h pixels (world_map.h's projection,
 * the locator's middle): 0, or -1 */
int scout_spot_xy(const struct scout_spot *p, int w, int h, int *x, int *y);

/* the slot planned now: the next band and the seconds to its hop (for
 * the screen); -1 when not running or not known */
int scout_next(const struct scout *s, int32_t utc_ms, int *secs);

#endif
