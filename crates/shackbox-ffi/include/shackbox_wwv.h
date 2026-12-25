/* WWV/WWVH 100 Hz time-code receive for ShackBox
 * (shackbox-modes, crates/wwv and crates/shackbox-ffi/src/wwv_if.rs).
 *
 * WWV (Fort Collins) and WWVH (Hawaii) send a UTC time code on a 100 Hz
 * subcarrier of their AM signal: one bit a second, a 60-second BCD frame
 * (NIST SP 432). Lock to it and you get the full UTC date and time, the
 * daylight-saving flags, a leap-second warning and the UT1 - UTC
 * correction, so the clock can be set or checked with no GPS and no
 * internet.
 *
 * Push AM audio (8000, 12000, 16000, 24000 or 48000 Hz, signed 16-bit
 * mono); take each decoded frame. A frame takes one minute to arrive, and
 * the receiver needs to find the top of a minute first, so the first decode
 * comes after about two minutes of good signal. A returned frame is already
 * structurally checked (the reference hole, at least five of six markers,
 * valid BCD); `confidence` grades the rest and `agree` counts consecutive
 * frames that stepped by one minute - wait for agree >= 2 before trusting a
 * clock set. Receive only: nothing here transmits. Tested on synthetic
 * audio only. Integers and pointers only; one task. */
#ifndef SHACKBOX_WWV_H
#define SHACKBOX_WWV_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_wwv_time {
    uint16_t year;          /* full year, e.g. 2026 */
    uint16_t day_of_year;   /* 1..366 */
    uint8_t  month;         /* 1..12  */
    uint8_t  day;           /* 1..31  */
    uint8_t  hour;          /* 0..23 UTC */
    uint8_t  minute;        /* 0..59 */
    uint8_t  dst1;          /* DST-change flag (second 2) */
    uint8_t  dst2;          /* DST-in-effect flag (second 55) */
    uint8_t  leap_warning;  /* 1 in a month with a leap second */
    uint8_t  ut1_positive;  /* UT1-UTC sign: 1 = + */
    uint8_t  ut1_dsec;      /* |UT1-UTC| in tenths of a second, 0..7 */
    uint8_t  confidence;    /* 0..100 */
    uint16_t agree;         /* consecutive one-minute-step frames (>=1) */
    uint32_t since_ref_ms;  /* ms from the top of the minute to the decode */
    uint32_t seq;           /* frames decoded since rx_start */
};

#define SBX_WWV_SIGNAL 1   /* sbx_wwv_rx_state() bits */
#define SBX_WWV_LOCKED 2
#define SBX_WWV_SYNCED 4

/* Start/restart for audio at rate_hz (8000/12000/16000/24000/48000, any
 * multiple of 100 from 4000 to 48000). 0, or -1 for a rate not taken
 * (the receiver is then stopped). Forgets everything decoded so far. */
int  sbx_wwv_rx_start(int rate_hz);
/* Stop: every call does nothing until the next rx_start. */
void sbx_wwv_rx_stop(void);
/* Push AM audio. */
void sbx_wwv_rx_push(const int16_t *x, int n);
/* Status bits (SBX_WWV_*). 0 before rx_start. */
int  sbx_wwv_rx_state(void);
/* Frames decoded since rx_start. */
int  sbx_wwv_frames(void);
/* Take the newest decoded frame: 1 and fills *out, or 0 (none waiting).
 * Each decode is given once. */
int  sbx_wwv_take(struct sbx_wwv_time *out);

#ifdef __cplusplus
}
#endif
#endif
