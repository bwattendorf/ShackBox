/* The antenna analyzer's transmit side (sweep_tx.c): an SWR sweep across
 * the amateur band the radio is on, a short low-power carrier on each
 * step, read from the radio's own bridge (FORL, REFL: |G| only, no
 * phase), then the callsign as a CW ID. The SWR page (swr_ui.c) starts
 * and stops it and draws what it found. docs/ANTENNA_SWEEP.md has the
 * design and the bench checks.
 *
 * NOT BENCH-TESTED. Locked (gen_tx.h GEN_TX_BENCH_SWEEP 0) until Bruce's
 * bench check passes: dummy load first.
 *
 * Bruce's decisions (2026-12-18), as built:
 *   - The sweep alone may use up to 5 % power (tx_guard_sweep_ceiling:
 *     the lower of TX_GUARD_SWEEP_MAX_PCT and the build's ceiling), and
 *     only on its own keying (TXG_SRC_SWEEP, TXG_SRC_SWEEP_ID) while a
 *     sweep is open in tx_guard; everything else stays at Max TX Power.
 *   - A step over 5:1 unkeys at once (tx_guard's trip, or two readings
 *     over 5:1 here, whichever comes first), is marked "over 5:1", and
 *     the sweep goes on to the next step (tx_guard_sweep_clear_swr clears
 *     only a trip the sweep's own keying latched).
 *   - Into an antenna inside the amateur bands only: every step inside
 *     one allocation of the region's plan (tx_guard_freq), refused
 *     otherwise; a carrier in CW, the shortest dwell that gives a steady
 *     reading; the callsign as a CW ID at the end of each sweep, through
 *     the CW keyer (cw_key_send_id) at the sweep's power; no callsign, no
 *     start.
 *   - Transmit ON and a real touch to start (gen_tx_arm); tx_guard's own
 *     limits (a step's key-down, the sweep's time on the air, sweeps an
 *     hour, the rest between); stopped by Transmit OFF, STOP, the page
 *     closing, any refusal, the watchdog.
 *
 * Who calls what: the gui task starts (sweep_start) and asks to stop
 * (sweep_stop, also from any task); main.c's radio loop runs it every
 * 10 ms (sweep_poll), the one place it moves on; the gui task reads the
 * points and the summary. */
#ifndef SWEEP_TX_H
#define SWEEP_TX_H

#include <stdint.h>

#define SWEEP_POINTS       25           /* steps across the band */
#define SWEEP_POINTS_MAX   25
#define SWEEP_EDGE_HZ      1000         /* the first and last step this far inside the band */
#define SWEEP_ASK_S        1            /* radio_tx_ask's seconds for a step (tx_guard: 1 s key-down) */
#define SWEEP_SETTLE_MS    40           /* keyed: readings before this are not used */
#define SWEEP_STEADY_N     3            /* readings in a row that agree: steady */
#define SWEEP_STEP_MAX_MS  600          /* keyed this long with no steady reading: let go */
#define SWEEP_TUNE_MS      1000         /* the radio on the step's frequency by then */
#define SWEEP_TUNE_SETTLE_MS 20         /* tuned: this long before keying */
#define SWEEP_REFUSED_MS   700          /* asked, not on by then: refused (as GEN_TX_REFUSED_MS) */
#define SWEEP_OFF_MS       1500         /* let go, off by then */
#define SWEEP_LOW_RUN      3            /* steps in a row too weak to read: stop */
#define SWEEP_ID_WPM       20           /* the ID: on the step with the lowest SWR */
#define SWEEP_ID_MS        25000        /* the ID done by then */
#define SWEEP_OVER_N       2            /* readings in a row over 5:1: over 5:1 */
#define SWEEP_SWR_TRIP10   50           /* SWR x 10: over this, over 5:1 (tx_guard's trip) */

/* what a step found */
enum sweep_mark {
    SWEEP_MARK_NONE,                    /* not swept */
    SWEEP_MARK_OK,                      /* a steady reading: swr_x10 */
    SWEEP_MARK_OVER5,                   /* over 5:1: unkeyed at once */
    SWEEP_MARK_LOW,                     /* FORL never over the floor: too little power to read */
    SWEEP_MARK_UNSTEADY                 /* no steady reading in SWEEP_STEP_MAX_MS: swr_x10 the last */
};

struct sweep_point {
    uint32_t hz;
    int16_t swr_x10;                    /* SWEEP_MARK_OK, _UNSTEADY: the reading; else 0 */
    uint8_t mark;                       /* enum sweep_mark */
};

/* why a sweep ended */
enum sweep_end {
    SWEEP_END_NONE,                     /* running, or none yet */
    SWEEP_END_DONE,                     /* every step and the ID */
    SWEEP_END_STOPPED,                  /* STOP, or the page closed */
    SWEEP_END_TX_OFF,                   /* SET > Function > Transmit turned OFF */
    SWEEP_END_LOCKED,                   /* locked or disarmed meanwhile (gen_tx) */
    SWEEP_END_REFUSED,                  /* tx_guard refused (sweep_guard_why says why) */
    SWEEP_END_CUT,                      /* radio.c cut a step (time-out, PA current) */
    SWEEP_END_FAULT,                    /* the watchdog forced the transmitter off */
    SWEEP_END_NO_CAL,                   /* no SWR calibration on this band */
    SWEEP_END_LOW,                      /* SWEEP_LOW_RUN steps too weak to read */
    SWEEP_END_TUNE,                     /* the radio did not tune to a step */
    SWEEP_END_BUSY,                     /* another transmission came */
    SWEEP_END_ID,                       /* the CW ID refused or cut */
    SWEEP_END_NO_ID                     /* every step over 5:1 (or unread): no ID tried, it would trip too */
};

enum sweep_state {
    SWEEP_IDLE,                         /* nothing yet */
    SWEEP_STARTING,                     /* asked (sweep_start), the radio loop not yet there */
    SWEEP_RUNNING,                      /* stepping */
    SWEEP_ID,                           /* sending the ID */
    SWEEP_ENDING,                       /* letting go, putting the radio back */
    SWEEP_ENDED                         /* sweep_end() says why */
};

/* refusals of sweep_start beyond tx_guard.h's */
#define SWEEP_NO_CALL (-1)              /* no callsign (SET > My Station) */

/* The steps for a sweep around @dial_hz: SWEEP_POINTS evenly from the
 * allocation's low edge + SWEEP_EDGE_HZ to its high edge - SWEEP_EDGE_HZ,
 * in the region's plan (tx_guard_band_of), each checked by tx_guard_freq
 * as a CW carrier. TXG_OK and @out filled (@n points), or
 * TXG_OUT_OF_BAND (the dial outside every allocation, or a step that
 * would leave it): nothing to sweep. Pure: the tests run it. */
int sweep_plan(uint32_t dial_hz, struct sweep_point *out, int *n);

/* -- the gui task: from the START key (a touch on the panel, just now).
 * TXG_OK: asked (the radio loop opens it with tx_guard_sweep_begin,
 * which may still refuse: sweep_end then says SWEEP_END_REFUSED); else
 * why not, nothing asked:
 *   TXG_TX_OFF       Transmit OFF (first)
 *   TXG_LOCKED       locked (GEN_TX_BENCH_SWEEP 0, not unlocked), or the
 *                    radio not ready, or a sweep or transmission on
 *   TXG_NO_OPERATOR  no touch on the panel just now
 *   SWEEP_NO_CALL    @call is not a callsign (station.h)
 *   TXG_OUT_OF_BAND  the dial is not in an amateur band (sweep_plan) */
int sweep_start(const char *call);
/* any task: end it at the next poll (STOP, the page closing) */
void sweep_stop(void);
/* main.c's radio loop, every 10 ms */
void sweep_poll(void);

int sweep_state(void);                  /* enum sweep_state */
int sweep_end(void);                    /* enum sweep_end: the last sweep's */
int sweep_guard_why(void);              /* SWEEP_END_REFUSED: tx_guard's why */
int sweep_running(void);                /* STARTING .. ENDING */
int sweep_count(void);                  /* the steps planned (0 none) */
int sweep_done(void);                   /* the steps swept so far */
/* step @i, 0 if none (any task: a copy may be a step behind) */
const struct sweep_point *sweep_point(int i);

/* What a sweep found: the lowest SWR and where, and the 2:1 bandwidth
 * around it (the run of steps at or under 2:1 that holds the minimum,
 * from its first step to its last; a step over 5:1, too weak or unsteady
 * ends the run). */
struct sweep_summary {
    int min_i;                          /* -1: no steady reading */
    int min_swr_x10;
    uint32_t min_hz;
    uint32_t bw2_lo, bw2_hi;            /* 0, 0: the minimum is over 2:1 */
    uint8_t bw2_lo_clip, bw2_hi_clip;   /* 1: the run reaches that end of the sweep (wider really) */
    int over5;                          /* steps marked over 5:1 */
    int low;                            /* steps too weak or unsteady */
};
/* Pure: the tests run it. 0, or -1 if @n has no steady reading */
int sweep_summarize(const struct sweep_point *p, int n, struct sweep_summary *out);

#endif
