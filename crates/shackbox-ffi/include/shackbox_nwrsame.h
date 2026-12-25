/* NOAA Weather Radio SAME / EAS receive (47 CFR 11.31), receive only.
 *
 * Push FM receive audio (8000, 12000, 16000 or 24000 Hz) with
 * sbx_nwr_push(); take decoded warning headers and End Of Message codes
 * with sbx_nwr_take(). Each header is voted from the three transmitted
 * copies (2 of 3 must agree on every byte). sbx_nwr_set_counties() limits
 * the "for me" flag to the receiver's own counties. sbx_nwr_tone() reports
 * the 1050 Hz attention tone. Nothing here transmits. One task. */
#ifndef SHACKBOX_NWRSAME_H
#define SHACKBOX_NWRSAME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Longest raw header text (voted bytes up to the terminator). */
#define SBX_NWR_TEXT_MAX 268
/* Most location codes in a header (47 CFR 11.31(c)). */
#define SBX_NWR_MAX_LOC 31

/* A decoded message. */
struct sbx_nwr_msg {
    uint8_t kind;        /* 1 = warning header (ZCZC), 2 = End Of Message (NNNN) */
    uint8_t for_me;      /* 1 if it covers a set county, or no filter is set */
    uint8_t loc_count;   /* number of location codes (0..31) */
    uint8_t reserved;
    uint8_t org[4];      /* originator, NUL-terminated (e.g. "WXR") */
    uint8_t event[4];    /* event code, NUL-terminated (e.g. "TOR") */
    uint8_t station[9];  /* station id, NUL-terminated (up to 8 chars) */
    uint8_t reserved2;
    uint16_t reserved3;
    uint16_t purge_min;  /* valid period in minutes (from +TTTT) */
    uint16_t issue_day;  /* issue day of year 1..366 (JJJ) */
    uint8_t issue_hour;  /* 0..23 */
    uint8_t issue_min;   /* 0..59 */
    uint16_t text_len;   /* length of the raw header text (no NUL) */
    uint32_t locations[SBX_NWR_MAX_LOC]; /* PSSCCC codes as numbers */
    uint32_t seq;        /* counts messages since sbx_nwr_init */
};

/* Counts for a status display. */
struct sbx_nwr_counts {
    uint32_t preambles;
    uint32_t alerts;
    uint32_t eoms;
    uint32_t discarded;  /* triples with no two agreeing valid copy */
    uint32_t filtered;   /* alerts covering none of the set counties */
    uint32_t msgs_lost;  /* finished messages overwritten before taken */
};

/* Start (or restart) for rate_hz audio (8000/12000/16000/24000). Keeps the
 * county filter. Returns 0, or -1 for an unsupported rate. */
int sbx_nwr_init(int rate_hz);

/* Set the receiver's own counties (PSSCCC or 0SSCCC); n = 0 means no
 * filter. At most 16 kept. Returns the number kept, or -1 on a NULL list
 * with n > 0. */
int sbx_nwr_set_counties(const uint32_t *codes, int n);

/* Audio in (n samples at x). */
void sbx_nwr_push(const int16_t *x, int n);

/* End a message in progress when the audio stops (squelch closed). */
void sbx_nwr_flush(void);

/* Take the oldest finished message into *out and its raw header text
 * (NUL-terminated) into text (cap bytes; text may be NULL with cap 0).
 * Returns 1 if one was taken, 0 if none. */
int sbx_nwr_take(struct sbx_nwr_msg *out, char *text, int cap);

/* The counts since sbx_nwr_init. */
void sbx_nwr_counts(struct sbx_nwr_counts *out);

/* 1 if the 1050 Hz attention tone is present now, else 0. */
int sbx_nwr_tone(void);

/* The received level (0 when silent; arbitrary units). */
int sbx_nwr_level(void);

/* Expiry time from an issue time and valid period, wrapping within a year
 * of year_days (365 or 366). Any out pointer may be NULL. */
void sbx_nwr_expiry(int issue_day, int issue_hour, int issue_min,
                    int purge_min, int year_days, uint16_t *out_day,
                    uint8_t *out_hour, uint8_t *out_min);

#ifdef __cplusplus
}
#endif

#endif
