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

/* A slot's first sample counted from the slot before (@counted), put right
 * by the clock's (@by_clock, ft8_slot_first's). A little receive audio can
 * go missing, about 20 ms a slot, and counted in samples alone each slot
 * began that much later than the one before, 1 s after ten minutes [radio
 * logs, 2026-12-18 and 2026-12-28, #106]. Moved only when two slots
 * running are FT8_DRIFT_MS or more off the same way, by the smaller of the
 * two: the clock's own unsteadiness is left alone. More than
 * FT8_DRIFT_MAX_MS is a clock that was set, not audio lost: left alone too.
 * *@held is the last slot's, ms: 0 at the start. */
#define FT8_DRIFT_MS 100
#define FT8_DRIFT_MAX_MS 3000
uint32_t ft8_slot_steer(uint32_t counted, uint32_t by_clock, uint32_t rate, int *held);

/* How long a slot's decode may take, ms, begun @behind_ms after the slot's
 * end: all to two thirds of a slot (10 s, FT4 5 s) after that end, 0 the
 * first round only (which always ends). What a round takes grows with the
 * signals heard: all three took 7 to 21 s on the radio, and one that outran
 * the 16 s of audio kept lost the next slot or two (#100, #106). Until rc.2
 * one slow decode meant a single round from then on; now each slot gets the
 * rounds it has time for. */
int ft8_decode_ms(int slot_ms, int behind_ms);

/* The same, keeping the next decodes on time. The audio that came in during
 * a decode takes time to work through, so with every decode run to its limit
 * each one began about 3 s late, slot after slot (#106, 34 slots of a busy
 * 40 m [radio, 2026-12-28]). *@until, ms after the slot's end, is where the
 * limit is now (0: not yet set); a decode begun late brings it down by as
 * much, one begun on time lets it up again a little: between a third and two
 * thirds of a slot. */
int ft8_decode_paced(int slot_ms, int behind_ms, int *until);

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
