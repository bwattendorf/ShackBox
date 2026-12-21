/* Satellite uplink/downlink planner for ShackBox (shackbox-modes,
 * crates/sat/src/uplink.rs, birds.rs and crates/shackbox-ffi/src/satup_if.rs).
 *
 * FREQUENCIES ONLY. Nothing here keys the radio, asks for transmit or
 * touches PTT: it says what to send and receive on, second by second, and
 * which CTCSS tone the uplink needs. Whether anything is ever sent is the
 * firmware's transmit check (Transmit switch, power cap, SWR trip,
 * watchdog).
 *
 * Use with shackbox_sat.h: load the element sets and set the station
 * there, pick a plan here (a bird from the table, or an FM or linear
 * transponder by hand), then ask sbx_satup_at / sbx_satup_plan with the
 * satellite's index from sbx_sat_find.
 *
 *  - FM birds: the uplink is pre-corrected so the satellite hears its
 *    nominal frequency; the downlink is given as the ground hears it.
 *  - Linear transponders: the operator picks a point in the downlink
 *    passband (satellite frame, "one true frequency"); uplink and downlink
 *    both move every second so that point stays put on the transponder.
 *    Inverting birds are worked LSB up, USB down.
 *
 * Every frequency given out, nominal or Doppler-shifted, lies inside an
 * amateur-satellite allocation for its direction; otherwise the call is
 * refused (never clamped). AO-7 mode B (432 MHz uplink) is refused so.
 * The bird table's status is as of sbx_satup_table_date(): show it.
 *
 * Integers and pointers only: Hz uint32_t, tones in tenths of a hertz,
 * Unix milliseconds, range rate mm/s (negative while approaching),
 * centidegrees. One task only (the same task as sbx_sat_*). */
#ifndef SHACKBOX_SATUP_H
#define SHACKBOX_SATUP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_SATUP_NAME_BUF        12

/* Errors (negative returns). -1..-3 and the SGP4 errors -11..-16 are as
 * in shackbox_sat.h. */
#define SBX_SATUP_E_INDEX         (-1)   /* no such bird or satellite */
#define SBX_SATUP_E_NO_OBSERVER   (-2)
#define SBX_SATUP_E_ARG           (-3)
#define SBX_SATUP_E_OUTSIDE_UP    (-20)  /* uplink outside the amateur-satellite bands */
#define SBX_SATUP_E_OUTSIDE_DOWN  (-21)  /* downlink outside them */
#define SBX_SATUP_E_PASSBAND      (-22)  /* point outside the passband (or an FM plan) */
#define SBX_SATUP_E_BAD_PASSBAND  (-23)  /* edges reversed or widths differ */
#define SBX_SATUP_E_TONE          (-24)  /* not one of the 50 CTCSS tones */
#define SBX_SATUP_E_STEP          (-25)  /* tuning step over 100 kHz */
#define SBX_SATUP_E_NO_PLAN       (-26)  /* no sbx_satup_use_* yet */
#define SBX_SATUP_E_RANGE_RATE    (-27)  /* not believable (over 20 km/s) */

#define SBX_SATUP_KIND_FM         0
#define SBX_SATUP_KIND_LINEAR     1
#define SBX_SATUP_KIND_LINEAR_INV 2

#define SBX_SATUP_ACTIVE          0
#define SBX_SATUP_PART_TIME       1      /* sunlight only, scheduled, testing, intermittent */
#define SBX_SATUP_UNRELIABLE      2
#define SBX_SATUP_INACTIVE        3

struct sbx_satup_bird {
    char     name[SBX_SATUP_NAME_BUF];  /* "SO-50", "AO-7 B"; zero-terminated */
    uint32_t norad;
    uint32_t up_lo_hz, up_hi_hz;        /* FM: lo == hi */
    uint32_t dn_lo_hz, dn_hi_hz;
    uint16_t ctcss_dhz;                 /* uplink tone, 0 none */
    uint16_t arm_ctcss_dhz;             /* tone that switches it on first (SO-50: 744) */
    uint8_t  kind;                      /* SBX_SATUP_KIND_* */
    uint8_t  status;                    /* SBX_SATUP_ACTIVE.. */
    uint8_t  ic705_ok;                  /* 1: the IC-705 can work it */
    uint8_t  plannable;                 /* 1: the planner accepts it */
};

struct sbx_satup_freqs {
    int64_t  unix_ms;
    uint32_t up_hz;                     /* ground transmit, rounded to the step */
    uint32_t dn_hz;                     /* ground receive, rounded to the step */
    int32_t  range_rate_mm_s;
    int32_t  up_err_mhz;                /* satellite hears target + this (mHz) */
    int32_t  dn_err_mhz;                /* receiver on target + this (mHz, satellite frame) */
    uint16_t az_cdeg;
    int16_t  el_cdeg;
    uint16_t ctcss_dhz;                 /* uplink tone, 0 none */
    uint16_t pad;
    uint32_t pad2;
};

/* The table's source date as YYYYMMDD (status changes often). */
int32_t sbx_satup_table_date(void);
int sbx_satup_bird_count(void);
int sbx_satup_bird(uint32_t i, struct sbx_satup_bird *out);
/* First entry with this catalog number (AO-7: mode A), or E_INDEX. */
int sbx_satup_bird_find(uint32_t norad);

/* Choose a plan. step_hz: 0 or 1 = 1 Hz, at most 100000. On a refusal the
 * previous plan is kept. */
int sbx_satup_use_bird(uint32_t i, uint32_t step_hz);
int sbx_satup_use_fm(uint32_t up_hz, uint32_t dn_hz, uint16_t ctcss_dhz, uint32_t step_hz);
int sbx_satup_use_linear(uint32_t up_lo_hz, uint32_t up_hi_hz, uint32_t dn_lo_hz, uint32_t dn_hi_hz,
                         uint8_t inverting, uint32_t point_hz, uint32_t step_hz);
/* Move a linear plan's point (downlink, satellite frame). */
int sbx_satup_set_point(uint32_t point_hz);
/* Which point a receiver tuned to heard_hz is on at this range rate. */
int sbx_satup_point_from_heard(uint32_t heard_hz, int32_t range_rate_mm_s, uint32_t *point_hz);
/* The plan's tone (tenths of Hz, 0 none) or E_NO_PLAN. The tone samples
 * come from shackbox_tonesq.h's encoder. */
int sbx_satup_ctcss_dhz(void);

/* Frequencies for satellite sat_idx (shackbox_sat.h) at unix_ms. */
int sbx_satup_at(uint32_t sat_idx, int64_t unix_ms, struct sbx_satup_freqs *out);
/* Every step_ms (>= 100) from from_ms to to_ms (last at to_ms), at most
 * cap. Returns how many, or an error if the first point is refused; a
 * later refusal ends the list there. */
int sbx_satup_plan(uint32_t sat_idx, int64_t from_ms, int64_t to_ms, uint32_t step_ms,
                   struct sbx_satup_freqs *out, uint32_t cap);
/* Speed of light used, m/s. */
uint32_t sbx_satup_c_m_s(void);

#ifdef __cplusplus
}
#endif

#endif
