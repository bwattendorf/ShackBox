/* "UTC now, and how good": the one place that answers it for the clocks,
 * the pages and the logbook (utc_clock.c). The best there is, in order:
 *
 *   UTC_GPS       the GPS's, current (timeset_ok)
 *   UTC_NET       the network's (app/qso_ntp.h: SET > Time Set > NTP
 *                 Function, OFF until the owner turns it on and chooses a
 *                 server), carried on by the tick; it gives way to UTC_HELD
 *                 when that is the younger of the two. After 6 hours without a
 *                 new answer it gives way to a younger one of the PC's too; 12
 *                 hours at most
 *   UTC_PC        the PC's, given over the USB cable (rtos/ontime.h, the
 *                 console's "time"), carried on by the tick, 12 hours at
 *                 most; it gives way to UTC_HELD when that is the
 *                 younger of the two (both run on by the same tick)
 *   UTC_HELD      the GPS's earlier in this power-on, carried on by the
 *                 tick, UTC_HOLD_MS at most
 *   UTC_CHIP      the clock chip's (drivers/rtc_rx8803.h), with its
 *                 difference from UTC as the GPS once showed it
 *   UTC_CHIP_RAW  the clock chip's, its difference from UTC not known: a
 *                 date, but which zone's cannot be said. Never used as a
 *                 time; the start-up Morse alone looks at the date
 *   UTC_NONE      none
 *
 * THE CHIP IS NOT WRITTEN. Stock firmware sets it, to UTC or to the
 * operator's local time: not known. So when the GPS's time is steady the
 * chip is compared with it, and the difference (chip - UTC, seconds) kept
 * in the settings (rtc_off, rtc_off_at). At the next power-on chip - that
 * is UTC before the GPS has a satellite. If the clock is changed in stock
 * meanwhile, the chip's time is wrong until the GPS comes and shows it (the
 * difference is then kept anew): so a chip time is "probably right", is
 * said to be the chip's, marks a logged contact "check time" (qso_time.h,
 * 'H'), and never does what must be right:
 *
 * NOT FOR what must be on time: transmitting in slots (FT8, WSPR, JS8:
 * ft8_rx_utc_ms, js8_utc_ms), the satellites' passes, POTA's day. Those ask
 * the one rule of rtos/ontime.h (the GPS's time, else the network's or a PC's
 * given over the USB cable while it is fresh and right enough, else none), never the chip's time or the
 * GPS's earlier one. NOT FOR the online update's certificate and version
 * dates (upd_run.c), reports sent to others, or a time put on the air
 * either: those ask the GPS alone (timeset_ok, timeset_unix,
 * gps_utc_minutes), which this leaves as they were. The network's time is
 * not authenticated: one more reason for them. A new caller chooses.
 *
 * No task may read the chip but the gui task (utc_clock_poll); everything
 * else here is safe from any task. */
#ifndef UTC_CLOCK_H
#define UTC_CLOCK_H

#include <stdint.h>
#include "rtc_rx8803.h"

/* 1: the chip is set right from the GPS when it is wrong by UTC_SET_S or
 * more, in the zone it is found in (its difference from UTC to the quarter
 * hour), at most once a day. 0, the default: never written. The owner's to
 * decide: the chip is stock's too (docs/ic705/BOARD.md, "The clock chip"). */
#ifndef UTC_CLOCK_SET_CHIP
#define UTC_CLOCK_SET_CHIP 0
#endif

enum utc_src { UTC_NONE, UTC_CHIP_RAW, UTC_CHIP, UTC_HELD, UTC_PC, UTC_NET, UTC_GPS };

struct utc_now {
    enum utc_src src;
    uint32_t unix_s;                    /* UTC; the chip's own time for UTC_CHIP_RAW; 0 none */
    uint32_t age_s;                     /* UTC_HELD: since the GPS was last heard; UTC_PC, UTC_NET: since it was given */
};

/* any task: the best time now; its src */
enum utc_src utc_clock_get(struct utc_now *o);
/* any task: UTC as Unix seconds from the GPS, the network, the PC, held, or the chip
 * with its difference known; 0 none */
uint32_t utc_clock_unix(void);

/* as timeset_date(), _utc(), _local() and _sync(), of utc_clock_get(): "--"
 * with none. The local time (tz_clock.h's offset) from the chip, the PC or
 * the network is "--" until the offset is known (Auto waits for a fix) */
void utc_clock_date(char *out, int size);
void utc_clock_utc(char *out, int size);
void utc_clock_local(char *out, int size);
void utc_clock_sync(char *out, int size);
int utc_clock_local_minutes(void);      /* the local minute of the day; -1 not known */

/* the gui task, once a second after charger_poll() (the same bus): the chip
 * read at the start, then every 10 minutes and when the GPS's time has
 * become steady; the difference learned and kept */
void utc_clock_poll(void);

/* ------------------------------------------- the rule, for the host tests */

#define UTC_HOLD_MS  (12u * 60u * 60u * 1000u)  /* as QSO_TIME_HOLD_MS */
#define UTC_STEADY   5                  /* polls in a row the GPS's time ran on right, with a fix */
#define UTC_READ_MS  (10u * 60u * 1000u)
#define UTC_RETRY_MS (60u * 1000u)      /* after UTC_TRIES reads that failed */
#define UTC_TRIES    5
#define UTC_RAW_MS   (24u * 60u * 60u * 1000u)  /* a chip time carried on by the tick at most */
#define UTC_KEEP_S   3                  /* a new difference is kept from this change on: under it, the
                                         * whole seconds' and the GPS sentence's own scatter */
#define UTC_SET_S    2
#define UTC_SET_MS   (24u * 60u * 60u * 1000u)

struct utc_off {                        /* settings.h's rtc_off, rtc_off_at */
    int32_t off;                        /* chip - UTC, s */
    uint32_t at;                        /* UTC when the GPS showed it; 0 never */
};

struct utc_rule {
    enum rtc_state st;                  /* the last read's */
    uint8_t asked, fails, compared, learned;
    uint32_t asked_ms;
    uint8_t have_raw;                   /* a good read: the chip's own time as Unix seconds ... */
    uint32_t raw, raw_ms;               /* ... at this tick */
    int32_t off;                        /* @learned in this power-on */
    uint8_t have_held;
    uint32_t held, held_ms;
    uint8_t steady;
    uint32_t last, last_ms;             /* the GPS's at the last poll */
    uint8_t was_set;
    uint32_t set_ms;
};

int utc_off_ok(const struct utc_off *k);
/* the best at @now_ms: @gps the GPS's UTC (0: not current), @k the kept
 * difference, @oldest: no earlier time is believed of the chip */
enum utc_src utc_rule_now(struct utc_rule *r, uint32_t gps, const struct utc_off *k, uint32_t oldest,
                          uint32_t now_ms, struct utc_now *o);
/* the PC's time in its place: @o as utc_rule_now left it, @pc the PC's UTC
 * (0: none), @pc_age_s old. Taken unless the GPS is current, or its
 * earlier time is no older than the PC's */
enum utc_src utc_rule_pc(struct utc_now *o, uint32_t pc, uint32_t pc_age_s);
/* the same with the network's */
enum utc_src utc_rule_net(struct utc_now *o, uint32_t net, uint32_t net_age_s);
/* once a second: @gps as above, 0 also without a fix */
void utc_rule_steady(struct utc_rule *r, uint32_t gps, uint32_t now_ms);
int utc_rule_due(const struct utc_rule *r, uint32_t now_ms);    /* 1: read the chip now */
/* what the read gave; 1: the difference from @gps (0 none) learned or changed */
int utc_rule_take(struct utc_rule *r, enum rtc_state st, const struct rtc_time *t, uint32_t gps,
                  uint32_t now_ms);
/* 1: @k is to be made the learned difference */
int utc_rule_keep(const struct utc_rule *r, const struct utc_off *k);
/* 1: the chip is wrong by UTC_SET_S or more in its own zone, and may be set
 * now: *@to its right time (Unix seconds, its zone) */
int utc_rule_set(const struct utc_rule *r, uint32_t gps, uint32_t now_ms, uint32_t *to);

#endif
