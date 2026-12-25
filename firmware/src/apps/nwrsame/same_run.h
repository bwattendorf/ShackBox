/* NWRSAME.BIN's work (same_run.c; docs/APPS.md, MANUAL "NOAA Weather Radio
 * alerts"): shackbox-modes' SAME / EAS receiver (include/shackbox_nwrsame.h,
 * 47 CFR 11.31) on the kit's receive audio (rxkit/rx_feed.h). It decodes
 * the SAME header NOAA Weather Radio (and the Emergency Alert System) send
 * before a warning: who sent it, what it is, which counties it covers, and
 * when it was issued and expires. A county list from the card
 * (\SHACKBOX\CONFIG\COUNTIES.TXT) marks the alerts that cover the
 * operator's own area.
 *
 * Receive only: nothing here keys, tunes or asks for a transmission; the
 * operator tunes a weather channel (the app offers the seven NWR
 * frequencies). The event code is shown as sent (e.g. "TOR") with a plain
 * category worked out from its last letter (W warning, A watch, E
 * emergency, S statement, the convention in 47 CFR 11.31); a few common
 * codes get a name, from the regulation's own list (public domain,
 * docs/PROVENANCE.md). No decoder's source was read.
 *
 * Pure: the app's task calls it (nwrsame_app.c), the host test too
 * (crates/shackbox-ffi/c/test_nwrsame_app.c, on the library's PC build). */
#ifndef SAME_RUN_H
#define SAME_RUN_H

#include <stdint.h>

#define SAME_ALERTS 8                   /* alerts kept for the screen, newest first */
#define SAME_LOCS   8                   /* location codes shown of an alert's up to 31 */
#define SAME_TEXT   120                 /* a shown header's raw text and its NUL */
#define SAME_EVENT_MAX 40               /* "TOR (Tornado Warning)" and the like */

/* a decoded warning kept for the screen */
struct same_alert {
    char org[4];                        /* "WXR", "EAS", "CIV", NUL-ended */
    char event[4];                      /* "TOR", NUL-ended */
    char station[9];                    /* "KGRR/NWS", cut to 8, NUL-ended */
    uint8_t for_me;                     /* covers a set county, or no filter */
    uint8_t loc_count;                  /* locations in the header (0..31) */
    uint32_t loc[SAME_LOCS];            /* the first few PSSCCC codes */
    uint16_t purge_min;                 /* the +TTTT valid period, minutes */
    uint16_t issue_day;                 /* JJJ day of year 1..366 */
    uint8_t issue_hour, issue_min;      /* HHMM, UTC */
    uint16_t exp_day;                   /* issue + purge, wrapping in the year */
    uint8_t exp_hour, exp_min;
    uint32_t seq;                       /* the library's count since the start */
    char text[SAME_TEXT];               /* the raw voted header, cut to fit */
};

/* the counts the library keeps, for a status line */
struct same_counts {
    uint32_t preambles, alerts, eoms, discarded, filtered, msgs_lost;
};

/* what the screen shows: a copy, the app's task makes it (same_run_view) */
struct same_view {
    int n;                              /* alerts kept (0..SAME_ALERTS) */
    struct same_alert a[SAME_ALERTS];   /* newest first */
    struct same_counts c;
    int tone;                           /* the 1050 Hz attention tone now */
    int level;                          /* the received level (0 silent) */
    int counties;                       /* county codes in the filter */
    uint32_t audio_ms;                  /* audio decoded */
    uint32_t last_eom_seq;              /* the newest End Of Message seen (0 none) */
};

/* start (again): everything decoded forgotten; the county filter kept.
 * @rate is 8000/12000/16000/24000. 0, or -1 if the library refused it. */
int same_run_start(int rate);
/* the county filter from COUNTIES.TXT's text (@len bytes): PSSCCC or SSCCC
 * codes separated by spaces, commas or new lines, a '#' to the line's end
 * a comment; the filter emptied first. The codes kept (0..16). */
int same_run_counties(const char *text, int len);
/* @n samples of audio at the started rate: the receiver fed, its finished
 * messages taken into the list */
void same_run_audio(const int16_t *x, int n);
/* audio stopped (squelch closed): end a message in progress */
void same_run_flush(void);
/* what the screen shows, now */
void same_run_view(struct same_view *v);

/* the event code @eee (3 letters, NUL-ended) as a line for the screen:
 * "<code> (<name or category>)", into @out (@cap bytes). The name comes
 * from a short list of common codes (47 CFR 11.31); any other code gets
 * the category of its last letter. @out is always NUL-ended. */
void same_run_event_line(const char *eee, char *out, int cap);

#endif
