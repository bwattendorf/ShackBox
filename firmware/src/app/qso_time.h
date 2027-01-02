/* The UTC a logged contact is stamped with, and where that time came from,
 * for the one whole-radio logbook (qso_log.c) and for every page that logs
 * (contest, POTA and the rest). The rule, in order (docs/LOGGING_DESIGN.md
 * C1.5):
 *   'G'  GPS time, when it is current (timeset_ok).
 *   'N'  network time (SNTP, qso_ntp.h: OFF until the owner turns it on),
 *        6 hours old at most, when the GPS has none.
 *   'H'  held: the last good time of this power-on, carried on by the
 *        radio's tick, for QSO_TIME_HOLD_MS (12 hours) at most;
 *        or, with none yet, the clock chip's, its difference from UTC as
 *        the GPS showed it at an earlier power-on (utc_clock.h).
 *   'M'  none: the operator must type it.
 * A contact is never refused for want of a clock and never stamped with a
 * made-up time; H and M contacts are marked "check time" and are not
 * uploaded by themselves until the operator confirms them (the upload side,
 * beta.4). Nothing here reads the card, keys or tunes. */
#ifndef QSO_TIME_H
#define QSO_TIME_H

#include <stdint.h>

#define QSO_TIME_HOLD_MS (12u * 60u * 60u * 1000u)  /* a lost clock held this long at most */

/* The time now, and its source. *date is YYYYMMDD, *time HHMMSS (UTC),
 * *src one of 'G' 'N' 'H' 'M' (any out pointer may be NULL). Returns 1 when
 * a time is known (src G/N/H), 0 when none (src 'M'). Safe from any task. */
int qso_time_now(uint32_t *date, uint32_t *time, char *src);

/* The held time this power-on carries, so a later fix can be remembered.
 * Shared state, written by qso_time_pick under the caller's lock. */
struct qso_time_hold {
    uint32_t unix_s;   /* the last good UTC, Unix seconds; 0 = none yet */
    uint32_t at_ms;    /* the tick (ms) the last good time was captured at */
    int valid;         /* a good time has been seen this power-on */
};

/* The pure rule, split out so the host tests drive it with canned inputs
 * (no GPS, no clock, no SNTP, no FreeRTOS). Given whether GPS has a current
 * time (@g, Unix seconds @gps_unix) and whether the network has one (@n,
 * @net_unix), the tick now @now_ms and the hold @h (updated in place when a
 * real fix is used), it fills the @date, @time and @src the caller gives
 * and returns 1 (G/N/H) or 0 (M). */
int qso_time_pick(int g, uint32_t gps_unix, int n, uint32_t net_unix, uint32_t now_ms,
                  struct qso_time_hold *h, uint32_t *date, uint32_t *time, char *src);

#endif
