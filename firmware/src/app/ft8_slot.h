/* FT8's 15 s UTC slots (FT4's 7.5 s cycles, JT65's minutes) against the receive audio
 * (ft8_slot.c): which sample a slot starts at, and the decodes kept for the
 * screen. No RTOS and no radio, for the host tests. */
#ifndef FT8_SLOT_H
#define FT8_SLOT_H

#include <stdint.h>

#define FT8_SLOT_MS    15000
#define FT4_SLOT_MS    7500             /* FT4's cycle: a day holds 11520 */
#define JT65_SLOT_MS   60000            /* JT65's period: a UTC minute */
#define FT8_LATE_MS    1000             /* a slot joined up to this late, from the audio kept */
#define FT8_LINES      64               /* the decodes kept */
#define FT8_TEXT       41

/* UTC milliseconds of the day from the GPS's last RMC (hh:mm:ss at
 * @rmc_ms, task ms) and the time now (@now_ms); -1 if it is too old */
int32_t ft8_utc_ms(int hh, int mm, int ss, uint32_t rmc_ms, uint32_t now_ms);

/* A slot to start now: @utc_ms is FT8_LATE_MS or less into one. Returns the
 * ms into it (0..FT8_LATE_MS), or -1: wait. */
int ft8_slot_late(int32_t utc_ms);
/* the same for slots of @slot_ms (FT8_SLOT_MS, FT4_SLOT_MS) */
int ft8_slot_late_in(int32_t utc_ms, int slot_ms);
/* the start of the slot after the one starting @start_ms (UTC ms of the
 * day), @slot_ms long: past midnight, 0 again */
uint32_t ft8_slot_next(uint32_t start_ms, int slot_ms);

/* Our own slot, from @start_ms (UTC ms of the day) and @slot_ms long, at
 * @utc_ms: how long ago it ended, ms (0 and up), or -1: not yet. By the
 * clock, never by the samples: the receive audio stops for 0.1 to 0.2 s
 * around each transmission, and counted in samples our slots came that much
 * later each time, after 13 CQs too late to key [HW, 2026-12-27]. */
int32_t ft8_slot_over(int32_t utc_ms, uint32_t start_ms, int slot_ms);

/* the slot's first sample: @w samples written so far at @rate Hz, @late_ms
 * into the slot */
uint32_t ft8_slot_first(uint32_t w, int late_ms, uint32_t rate);

/* One round or all rounds for the next decode. All rounds while the last
 * all-rounds decode took two thirds of a slot or less; once one took longer,
 * one round, until that time scaled by how the one-round time moved since
 * (the band quieter) fits again. Was: one round only after a slow decode,
 * so on a busy band (2026-12-23 on the radio, 20 m: all rounds 21.5 s, one
 * round 2 s) the choice flipped every slot, and each all-rounds decode
 * outran the 16 s of audio kept: two slots of every four lost. */
struct ft8_pace {
    uint32_t full_ms;                   /* the last all-rounds decode; 0 none yet */
    uint32_t fast_ref;                  /* the first one-round time after it; 0 none */
    uint32_t fast_last;                 /* the latest one-round time */
};
void ft8_pace_reset(struct ft8_pace *p);
int ft8_pace_fast(const struct ft8_pace *p, int slot_ms);        /* 1: one round */
void ft8_pace_took(struct ft8_pace *p, int fast, uint32_t ms);

/* the FT8 page's modes (its key under RETURN) */
enum ft8_mode { FT8_M_FT8, FT8_M_FT4, FT8_M_JT65, FT8_MODES };

/* @mode's period, ms: FT8_SLOT_MS, FT4_SLOT_MS or JT65_SLOT_MS (anything
 * else FT8's) */
int ft8_mode_slot_ms(int mode);

struct ft8_line {
    char text[FT8_TEXT];
    int16_t snr_db;
    uint16_t hz;                        /* audio Hz of the lowest tone */
    uint8_t mode;                       /* the mode it was heard in: FT8_M_* */
    uint32_t slot_s;                    /* the slot's start, UTC seconds of the day */
    /* the dial (USB) all through the slot, Hz: the signal is at RF dial +
     * hz; 0 the dial moved during the slot (not known) */
    uint32_t dial_hz;
};

/* the decodes: a ring, line i of all those ever put while i > seq - FT8_LINES */
struct ft8_lines {
    struct ft8_line line[FT8_LINES];
    uint32_t seq;                       /* lines put so far */
};

/* the slot's number in the day (0..5759) and its parity: FT8 stations
 * take turns, one in the even slots (:00 :30), the other in the odd */
#define FT8_SLOT_OF(s)   ((s) / 15u)
#define FT8_PARITY(s)    (FT8_SLOT_OF(s) & 1u)
/* FT4's 7.5 s cycle (0..11519) starting at UTC second @s (whole: a cycle
   starting on the half second has the second before) */
#define FT4_SLOT_OF(s)   (((s) * 2u + 1u) / 15u)
/* JT65's period (0..1439): the minute */
#define JT65_SLOT_OF(s)  ((s) / 60u)

/* Who sent @text into @call (at most @size - 1 characters): "CQ [DX|POTA|NA..]
 * CALL GRID" its CALL; "TO FROM ..." FROM. 0, or -1 (none: free text, a
 * hashed call "<...>"). */
int ft8_sender(const char *text, char *call, int size);

/* the @n-th word of @t (from 0, split at spaces) into @w (@size bytes, cut
 * to fit); its length, 0 none */
int ft8_word(const char *t, int n, char *w, int size);

void ft8_lines_put(struct ft8_lines *l, const struct ft8_line *x);
int ft8_lines_get(const struct ft8_lines *l, uint32_t i, struct ft8_line *out);   /* 0, or -1 gone or not yet */

#endif
