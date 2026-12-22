/* CW-skimmer DX alerts and ranked worklist for ShackBox (shackbox-modes,
 * crates/skimmer/src/alert.rs and crates/shackbox-ffi/src/skimalert_if.rs).
 *
 * Feed each callsign the skimmer decodes (shackbox_skim.h) together with
 * its DXCC entity code, resolved by the caller with the awards prefix
 * table (shackbox_awards.h, sbx_awards_lookup); pass 0 when it cannot be
 * resolved. Two things come out:
 *
 *  - DX alerts: sbx_skimalert_feed returns an alert when the call is on a
 *    wanted-call watch list (sbx_skimalert_watch_add), or when its DXCC
 *    entity is not yet worked (a "new one"; seed the worked entities with
 *    sbx_skimalert_mark_worked, e.g. from the logbook/awards tracker).
 *  - A ranked worklist of the strongest and freshest signals:
 *    sbx_skimalert_ranked reads it in order; sbx_skimalert_next returns the
 *    best signal not visited yet and marks it visited, so repeated calls
 *    step down the list. Hearing a station again makes it fresh (un-visited)
 *    so it returns to the top.
 *
 * The same call does not raise a watch alert again, and the same entity
 * does not raise a new-one alert again, within sbx_skimalert_set_window_ms
 * (default 10 minutes; 0 turns rate limiting off). Ranking is never rate
 * limited.
 *
 * RECEIVE/DECODE ONLY: nothing here tunes the radio or keys it. It only
 * suggests; the operator does the tuning. Offsets are audio offsets in the
 * passband, tenths of Hz (add/subtract from the dial as the sideband
 * says); SNR is tenths of dB in 500 Hz; speed is tenths of WPM. Integers
 * and pointers only; one task. A few kB of static RAM. Tested on synthetic
 * spot streams only (no radio). */
#ifndef SHACKBOX_SKIMALERT_H
#define SHACKBOX_SKIMALERT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Why a spot alerted. */
#define SBX_SKIMALERT_WATCH 1      /* on the wanted-call watch list */
#define SBX_SKIMALERT_NEW_ENTITY 2 /* a DXCC entity not yet worked */

struct sbx_skimalert {
    int32_t offset_dhz;     /* audio offset, tenths of Hz */
    int32_t snr_ddb;        /* SNR in 500 Hz, tenths of dB */
    uint32_t t_ms;          /* ms since sbx_skim_start */
    uint16_t wpm_x10;       /* speed, tenths of WPM */
    uint16_t dxcc;          /* DXCC entity (0 if unknown; set for NEW_ENTITY) */
    uint8_t kind;           /* SBX_SKIMALERT_WATCH or _NEW_ENTITY */
    uint8_t reserved[3];
    char call[12];          /* callsign, NUL-terminated */
};

struct sbx_skimalert_sig {
    int32_t offset_dhz;
    int32_t snr_ddb;
    uint32_t t_ms;
    uint16_t wpm_x10;
    uint16_t dxcc;
    char call[12];
};

/* Forget the session (ranked worklist and recent-alert memory); the watch
 * list, worked set and window are kept. */
void sbx_skimalert_reset(void);
/* The rate-limit window, ms (0 = no rate limiting). */
void sbx_skimalert_set_window_ms(uint32_t ms);

/* Add a wanted call (upper-cased). 1 if added, 0 if full, empty, too long,
 * already there, or NULL. */
int sbx_skimalert_watch_add(const char *call);
/* Empty the watch list. */
void sbx_skimalert_watch_clear(void);
/* How many calls are on the watch list. */
int sbx_skimalert_watch_len(void);

/* Mark a DXCC entity (1..=9999) already worked, so it is not a "new one".
 * 0 or out of range is ignored. */
void sbx_skimalert_mark_worked(uint16_t dxcc);
/* Forget every worked entity (all become "new" again). */
void sbx_skimalert_clear_worked(void);

/* Feed one decoded signal (dxcc 0 if not known). The ranked worklist is
 * always updated. 1 if an alert was written to *out, 0 if none, -1 for a
 * NULL call or NULL out. */
int sbx_skimalert_feed(const char *call, uint16_t dxcc, int32_t offset_dhz,
                       int32_t snr_ddb, uint16_t wpm_x10, uint32_t t_ms,
                       struct sbx_skimalert *out);

/* The best signal not visited yet at now_ms, marked visited, into *out.
 * 1 if written, 0 if all visited or the list is empty, -1 for NULL.
 * Only a suggestion: it never tunes. */
int sbx_skimalert_next(uint32_t now_ms, struct sbx_skimalert_sig *out);
/* Mark every ranked signal un-visited, so _next walks the list again. */
void sbx_skimalert_reset_visited(void);
/* How many signals are in the worklist. */
int sbx_skimalert_rank_len(void);
/* Entry i in rank order at now_ms (0 = best), into *out. 1 if written,
 * 0 if i is past the end, -1 for NULL or a bad index. */
int sbx_skimalert_ranked(int i, uint32_t now_ms, struct sbx_skimalert_sig *out);

#ifdef __cplusplus
}
#endif

#endif
