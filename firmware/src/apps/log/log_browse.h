/* LOG.BIN's browse core: one screenful of the one logbook, newest first,
 * with the winning revision of each contact and never a deleted one. Pure
 * (no card, no screen, nothing keys): it parses one ADIF record into the
 * row the page draws, and collects a window of the winning, non-deleted
 * records that qso_resolve feeds (a slice of the file, by file order).
 *
 * The caller resolves the log with app/qso_resolve.c (over a buffer, or
 * streamed from the card) and hands each winning record to log_win_emit;
 * the window keeps the records whose file-order number is in [lo, hi), so
 * the newest page is the last window of the whole count. Host-tested
 * (tests/test_log_browse.c). */
#ifndef LOG_BROWSE_H
#define LOG_BROWSE_H

#include <stdint.h>

#define LOG_CALL   16
#define LOG_MODE   12

/* one contact as the browse list shows it */
struct log_row {
    uint32_t date;      /* UTC YYYYMMDD */
    uint32_t time;      /* UTC HHMMSS */
    uint32_t freq_hz;   /* 0 if the record gave only a band */
    uint32_t id;        /* APP_SHACKBOX_ID, 0 unnumbered */
    uint32_t rev;       /* APP_SHACKBOX_REV of the winning record (for delete) */
    char call[LOG_CALL];
    char mode[LOG_MODE];
    uint8_t conf;       /* confirmations: 1 card, 2 LoTW, 4 eQSL */
};

#include "shackbox_logj.h"

/* Fill @out from a parsed entry. 1 if it has a call (a contact), 0 if not. */
int log_row_from_entry(const struct sbx_logj_entry *e, struct log_row *out);

/* Fill @out from one ADIF record @rec[0..n). 1 if it has a call (a contact),
 * 0 if not (a deletion record or junk: the caller skips it). */
int log_row_parse(const uint8_t *rec, uint32_t n, struct log_row *out);

/* A window collected from a resolved stream. @rows (the caller's, at least
 * (@hi - @lo) of them) take the records whose file-order number is in
 * [@lo, @hi); @total counts every winning record seen (so the caller learns
 * the whole count in a pass with lo == hi). */
struct log_win {
    struct log_row *rows;
    uint32_t want;          /* rows the buffer holds (hi - lo at most) */
    uint32_t lo, hi;        /* the file-order numbers to keep */
    uint32_t fi;            /* the running file-order number */
    uint32_t got;           /* rows stored so far */
    uint32_t total;         /* winning records seen so far */
};

void log_win_reset(struct log_win *w, struct log_row *rows, uint32_t want,
                   uint32_t lo, uint32_t hi);

/* Count @row and, if its file-order number is in [lo, hi), keep it. The
 * caller has already decided @row belongs (parsed, and passed any filter). */
void log_win_put(struct log_win *w, const struct log_row *row);

/* A qso_resolve emit callback (void (*)(const uint8_t *, uint32_t, void *)):
 * @user is a struct log_win. Parses the record and, if it is a contact,
 * counts and windows it (browse, no filter). */
void log_win_emit(const uint8_t *rec, uint32_t n, void *user);

#endif
