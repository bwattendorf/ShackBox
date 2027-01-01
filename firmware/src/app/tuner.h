/* An antenna tuner that tunes on a steady carrier (the ATU-10, docs/
 * TUNER_ATU10.md; others, docs/TUNERS.md): the tune's sequence, and the two settings.
 *
 * A pure state machine: no radio call, no clock, no task. The page
 * (tuner_ui.c) gives it what the radio reads and shows what it says.
 *
 *   IDLE -> ASKED -> CARRIER -> SETTLED -> DONE
 *             |         |          \-> CUT (the transmitter did not let go)
 *             |         |-> NO_POWER, TIMEOUT, STOPPED, CUT
 *             |-> STOPPED, REFUSED
 *
 * There is no cable to the tuner: it starts by its own button, or by itself
 * when the SWR is bad and has changed, and the SWR standing still again is
 * how the radio knows that it is done.
 *
 * LOCKED: TUNER_BENCH_OPEN is 0, so tuner_ask() refuses. It is a constant
 * of the build, not one of gen_tx's locks, so no console command opens it.
 * tuner_run.c takes tuner_want() to the transmitter (tx_guard.h,
 * tx_guard_tune_begin), and does nothing while the lock is 0; it opens after
 * the safety review and the bench (tools/test_tx_paths.py holds both). */
#ifndef TUNER_H
#define TUNER_H

#include <stdint.h>

#define TUNER_BENCH_OPEN 0              /* 0: LOCKED. 1 only after the safety review, for the bench */

#define TUNER_MAX_MS      19000         /* the carrier at most, whatever happens */
#define TUNER_START_MS    10000         /* no change of SWR for this long: the tuner did not start */
#define TUNER_STILL_MS    1500          /* the SWR standing still this long: done */
#define TUNER_WAIT_ON_MS  700           /* asked, and no carrier */
#define TUNER_WAIT_OFF_MS 1500          /* let go, and still on */
#define TUNER_LOW_MS      1000          /* too little power, or no SWR reading */
#define TUNER_MIN_MW      900           /* the tuner wants 1 W; our meter's margin off */
#define TUNER_MIN_PCT     10            /* 1 W of the radio's 10 */
#define TUNER_MAX_HZ      54000000u     /* taken as an HF and 6 m tuner */
#define TUNER_HAND_MS     1000          /* the operator's press at most this old */

/* the saved byte counts on from TUNER_SAVED_ATU10: new ones at the end */
enum tuner_type {
    TUNER_OFF, TUNER_ATU10,
    TUNER_T1,                           /* Elecraft T1: its TUNE held first, then a carrier within 3 s */
    TUNER_LDG,                          /* LDG Z-100Plus */
    TUNER_OTHER,                        /* any other that starts by its button or by itself */
    TUNER_BY_HAND,                      /* knobs: the operator turns them while the carrier is on */
    TUNER_TYPES
};
#define TUNER_HAND_STILL_MS 3000        /* BY_HAND: this long still, at TUNER_HAND_GOOD or under: done */
#define TUNER_HAND_GOOD     15          /* SWR 1.5 */
#define TUNER_POOR          30          /* over 3:1 still: a poor match (TUNER_W_POOR) */

enum tuner_state {
    TUNER_IDLE, TUNER_ASKED, TUNER_CARRIER, TUNER_SETTLED, TUNER_DONE,
    TUNER_NO_POWER, TUNER_TIMEOUT, TUNER_STOPPED, TUNER_CUT, TUNER_REFUSED,
    TUNER_STATES
};

/* why it is in that state */
enum tuner_why {
    TUNER_W_NONE,
    /* REFUSED */
    TUNER_W_OFF,                        /* the setting is OFF */
    TUNER_W_LOCKED,                     /* TUNER_BENCH_OPEN */
    TUNER_W_TX_OFF,                     /* Transmit OFF (also STOPPED: turned OFF during it) */
    TUNER_W_HAND,                       /* no press on the radio itself */
    TUNER_W_BAND,                       /* outside the band plan, or over TUNER_MAX_HZ */
    TUNER_W_WEAK,                       /* the power allowed is under 1 W */
    TUNER_W_BUSY,                       /* sending already, or the PTT held */
    TUNER_W_NO_CARRIER,                 /* asked, nothing came: the safeguards' note says why */
    /* DONE */
    TUNER_W_TUNED,
    TUNER_W_GOOD,                       /* it was good already */
    TUNER_W_POOR,                       /* over 3:1 still */
    /* NO_POWER */
    TUNER_W_LOW,
    TUNER_W_NO_READING,
    /* TIMEOUT */
    TUNER_W_NO_START,
    TUNER_W_LONG,
    /* STOPPED */
    TUNER_W_TOUCH,                      /* a key, a dial, the screen */
    TUNER_W_PTT,
    TUNER_W_PAGE,                       /* the page closed */
    TUNER_W_MOVED,                      /* the frequency or the mode changed */
    /* CUT */
    TUNER_W_PROTECT,                    /* the transmitter went off by itself */
    TUNER_W_STUCK,                      /* it did not go off */
    TUNER_WHYS
};

/* what tuner_ask() decides from */
struct tuner_ask {
    int type;                           /* enum tuner_type */
    int open;                           /* TUNER_BENCH_OPEN */
    int tx_on;                          /* SET > Function > Transmit */
    int hand;                           /* a press on the radio in the last TUNER_HAND_MS: never the console's,
                                           the web page's or CI-V's */
    int band_ok;                        /* the band plan allows a carrier at @hz */
    int busy;                           /* transmitting, or asked to, or the PTT held */
    int pct;                            /* the power it would have, % (tuner_pct) */
    uint32_t hz;
    int mode;
    uint32_t touches;                   /* tx_guard_touches() */
};

/* what the radio reads, at each poll */
struct tuner_in {
    int dt_ms;                          /* since the poll before */
    int on;                             /* the carrier is on */
    int mw;                             /* forward power, mW; -1 not known */
    int swr;                            /* SWR x 10; -1 no reading */
    int tx_on;                          /* Transmit is still ON */
    int ptt;                            /* the PTT, or the CW key */
    int closed;                         /* the page is closed */
    uint32_t hz;
    int mode;
    uint32_t touches;
};

struct tuner {
    int state, why;                     /* enum tuner_state, tuner_why */
    int type;                           /* enum tuner_type, as asked */
    int before, after;                  /* SWR x 10, 0 not measured */
    int mw;                             /* the last forward power, -1 */
    int swr;                            /* the last SWR x 10, 0 none */
    int wait_ms, on_ms;                 /* in ASKED or SETTLED; the carrier so far */
    int still_ms, ref;                  /* the SWR near @ref for this long */
    int low_ms, dark_ms;                /* too little power; no SWR reading */
    int moved;                          /* it went away from @before: the tuner works */
    int agree;                          /* readings alike, for @before */
    uint32_t hz, touches;
    int mode;
};

void tuner_init(struct tuner *t);
/* the operator's TUNE: ASKED (returns 1), or REFUSED with the reason (0).
 * Nothing while a tune runs (0) */
int tuner_ask(struct tuner *t, const struct tuner_ask *a);
void tuner_poll(struct tuner *t, const struct tuner_in *in);
/* STOP, a touch on the key itself */
void tuner_stop(struct tuner *t);
/* 1 only in ASKED and CARRIER: a carrier is wanted */
int tuner_want(const struct tuner *t);
int tuner_running(const struct tuner *t);
/* seconds the carrier may still last, rounded up; 0 when none runs */
int tuner_left_s(const struct tuner *t);
/* 1: it ended while the tuner may have been at work: its setting may be poor */
int tuner_half_done(const struct tuner *t);

/* the power a tune would have, %: the lowest of the tune power @w (watts),
 * RF POWER and the ceiling in force; nothing raises it */
int tuner_pct(int w, int rf_pct, int ceiling_pct);

/* the name on the screen; 0: TUNER_OFF, TUNER_OTHER and TUNER_BY_HAND are words of ui/lang */
const char *tuner_name(int type);

/* The page's test part: the SWR and the power while the transmitter is on,
 * whoever keyed it (TUNE's carrier, or the operator's own PTT, key or
 * carrier), and what that key-down read, kept until the next one. It only
 * reads: nothing here asks for a carrier. */

/* the SWR bar: @swr (x 10) as a place 0..TUNER_BAR_FULL along it, -1 for no
 * reading. 1 at its start, 1.5 a quarter along, 2 at 0.45, 3 at 0.7, and
 * 10 or more at its end */
#define TUNER_BAR_FULL 1000
int tuner_bar_pos(int swr);
/* the bar's three colours, in the sequence's own words: good up to
 * TUNER_HAND_GOOD, poor over TUNER_POOR */
enum tuner_zone { TUNER_Z_NONE, TUNER_Z_GOOD, TUNER_Z_FAIR, TUNER_Z_POOR };
int tuner_zone(int swr);

enum tuner_who {
    TUNER_WHO_NONE,
    TUNER_WHO_TUNE,                     /* the page's TUNE */
    TUNER_WHO_OTHER,                    /* anything else: the PTT, the key, another page */
};
struct tuner_seen {
    int on;                             /* transmitting now */
    int who;                            /* enum tuner_who: this key-down's, or the last one's */
    int on_ms;                          /* this key-down so far, counted up to TUNER_MAX_MS */
    int swr, mw;                        /* now: SWR x 10 (0 none), forward mW (-1 not known) */
    /* the key-down's, SWR x 10, 0 none (yet). TUNE's: the sequence's own
     * before and after. Another's: its first reading, and its last once it
     * has let go. @best the lowest that two readings in a row reached */
    int before, after, best;
    int last, prev;                     /* the reading just taken, the one before it */
};
void tuner_seen_init(struct tuner_seen *s);
/* after tuner_poll(), with the same @in. @ours: TUNE's carrier may still be
 * about though its sequence is over (tuner_run_busy(): a tune stopped before
 * its carrier showed); a key-down that begins then is TUNE's too. 1: a
 * key-down that is not TUNE's has begun (the last tune's result is old by
 * now) */
int tuner_seen_poll(struct tuner_seen *s, const struct tuner *t, const struct tuner_in *in, int ours);

/* SETTINGS.BIN bytes 930 and 931 (docs/SETTINGS_MAP.md) */
#define TUNER_SAVED_ATU10 0xC5          /* the type, and the next ones 0xC6..0xC9; anything else OFF */
#define TUNER_SAVED_1W    0xE1          /* the power: 0xE1..0xE3 1..3 W; anything else TUNER_W_DEFAULT */
#define TUNER_W_MAX       3
#define TUNER_W_DEFAULT   2
int tuner_type_of(int saved);
int tuner_type_saved(int type);
int tuner_watts_of(int saved);
int tuner_watts_saved(int w);

#endif
