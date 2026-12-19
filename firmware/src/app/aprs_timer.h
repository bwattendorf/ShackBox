/* The timed APRS beacon's clock (aprs_timer.c), apart from the tasks so
 * the host tests check it (Bruce, 2026-12-18: yes to a timed beacon). The
 * operator starts it on the APRS page (TIMER, a touch); a beacon then goes
 * every N minutes (APRS_TIMER_MIN_MIN .. APRS_TIMER_MAX_MIN) until any of:
 *   - the operator stops it (TIMER again, or the page closed);
 *   - SET > Function > Transmit OFF;
 *   - the dial or the mode changed from where it was started;
 *   - a beacon refused or cut by tx_guard (its own source's limits,
 *     TXG_SRC_TBEACON: one every 290 s at most, 12 an hour, 10 without a
 *     touch; the automatic-transmit watchdog; the band plan; SWR; TOT) or
 *     the radio never free for APRS_TIMER_LATE_S;
 *   - its arming lost (another mode armed, the lock put back).
 * It never starts again by itself: a new touch on TIMER. */
#ifndef APRS_TIMER_H
#define APRS_TIMER_H

#include <stdint.h>

#define APRS_TIMER_MIN_MIN 5            /* minutes between beacons, at least */
#define APRS_TIMER_MAX_MIN 60           /* ... at most */
#define APRS_TIMER_LATE_S  30           /* the radio busy this long at a beacon's time: stopped */

enum {
    APRS_TIMER_OFF,                     /* never started (or stopped and seen) */
    APRS_TIMER_WAIT,                    /* running, the next not yet due */
    APRS_TIMER_SEND,                    /* a beacon due now: send it */
    APRS_TIMER_STOPPED                  /* stopped: aprs_timer_why says why */
};
enum {
    APRS_STOP_NONE,
    APRS_STOP_OPERATOR,                 /* TIMER, or the page closed */
    APRS_STOP_TX_OFF,
    APRS_STOP_MOVED,                    /* the dial or the mode changed */
    APRS_STOP_LIMIT,                    /* tx_guard refused or cut a beacon */
    APRS_STOP_LATE,                     /* the radio not free in time */
    APRS_STOP_DISARMED,                 /* another mode armed, or locked */
    APRS_STOP_N
};

struct aprs_timer {
    uint8_t state;
    uint8_t why;
    uint8_t sending;                    /* a beacon asked: its result awaited */
    uint16_t every_s;
    uint32_t next_s;                    /* uptime s the next is due */
    uint32_t hz;
    int mode;
    uint32_t sent;
};

/* minutes held to APRS_TIMER_MIN_MIN .. APRS_TIMER_MAX_MIN */
int aprs_timer_minutes(int min);
/* started at @now_s on @hz in @mode, every @min minutes (held): the first
 * beacon at once */
void aprs_timer_start(struct aprs_timer *t, uint32_t now_s, int min, uint32_t hz, int mode);
void aprs_timer_stop(struct aprs_timer *t, int why);
/* every poll: APRS_TIMER_* now. @tx_on Transmit, @armed its arming */
int aprs_timer_poll(struct aprs_timer *t, uint32_t now_s, uint32_t hz, int mode, int tx_on, int armed);
/* the beacon of APRS_TIMER_SEND: @started 1 asked (its end to come), 0
 * the radio busy (tried again until APRS_TIMER_LATE_S), -1 refused */
void aprs_timer_asked(struct aprs_timer *t, uint32_t now_s, int started);
/* its end: @ok 1 sent, 0 refused or cut (stopped: APRS_STOP_LIMIT) */
void aprs_timer_done(struct aprs_timer *t, uint32_t now_s, int ok);
int aprs_timer_running(const struct aprs_timer *t);
const char *aprs_timer_why_text(int why);

#endif
