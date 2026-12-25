/* The NETS app's pure helpers (nets_view.c): the day/band filter, the
 * local and UTC time of a meeting, the weekday of a time, a net's days as
 * text, and the receiver mode to tune a net in. No LVGL, no board, no
 * clock and no library call, so tests/test_nets.c checks them. A net is a
 * `struct sbx_net` (shackbox_netfinder.h), the plain record the library
 * hands over. */
#ifndef NETS_VIEW_H
#define NETS_VIEW_H

#include <stdint.h>
#include "shackbox_netfinder.h"

/* the day filter: every day, the radio's today, or a weekday 0 Sunday .. 6 */
#define NETS_DAY_ALL   (-2)
#define NETS_DAY_TODAY (-1)

struct nets_filter {
    int day;                            /* NETS_DAY_ALL, NETS_DAY_TODAY, or 0..6 */
    int band;                           /* NETS_BAND_ALL, or 0 .. nets_band_count()-1 */
};

/* 1: @n could meet on weekday @wd (0 Sunday .. 6 Saturday), by its repeat
 * rule, counted in the net's own days (not its zone: a filter, not a
 * schedule). */
int nets_meets_wd(const struct sbx_net *n, int wd);
/* 1: @n passes @f. @today_wd is the radio's local weekday, used when
 * f->day is NETS_DAY_TODAY. */
int nets_passes(const struct sbx_net *n, const struct nets_filter *f, int today_wd);

/* "HH:MM" of a Unix time @u in UTC, into @out (cap >= 6) */
void nets_utc_hhmm(uint32_t u, char *out, int cap);
/* "HH:MM" of @u in local time, @off_min minutes east of UTC */
void nets_loc_hhmm(uint32_t u, int off_min, char *out, int cap);
/* the local date of @u minus UTC's date: -1, 0 or +1 (for a " -1d"/" +1d"
 * note when a local time is on another day) */
int nets_loc_daydelta(uint32_t u, int off_min);
/* the local weekday of @u (0 Sunday .. 6 Saturday), @off_min east of UTC */
int nets_weekday_at(uint32_t u, int off_min);

/* @n's days as text into @out: "Daily", "Mon Wed Fri" or "1st 3rd Wed" /
 * "Last Sun". @wd is the seven weekday abbreviations (Sun .. Sat), @daily
 * the word for every day, @last the word for the last week of the month
 * (so the caller gives the translated words; this stays pure). */
void nets_days_text(const struct sbx_net *n, const char *const wd[7], const char *daily,
                    const char *last, char *out, int cap);

/* a net mode's short name (SBX_NET_MODE_*): "FM", "USB", "DSTAR" ...;
 * "?" for one out of range */
const char *nets_mode_name(int mode);

/* the receiver mode (kit_radio.h KIT_*) to tune @net_mode (SBX_NET_MODE_*)
 * at @hz in; a digital-voice or data mode gets the nearest analog carrier
 * mode, enough to hear the channel (the app never transmits) */
int nets_kit_mode(int net_mode, uint32_t hz);

#endif
