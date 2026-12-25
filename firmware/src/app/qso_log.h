/* The one whole-radio logbook on the card and the one function that writes
 * to it (docs/LOGGING_DESIGN.md C1). Every page that logs a contact hands
 * it here; the file BOOK\LOG.ADI (sd_paths.h, \SHACKBOX\LOGS\BOOK, or
 * \IC-705\BOOK where the new folder could not be made) is the only one, and
 * qso_save is its only writer. It is ADIF 3.1.8, one record a line ended
 * <EOR> CR LF, only ever appended, so a pulled card or a power cut loses at
 * most the record being written; a record cut short is skipped when the log
 * is read again, and the next write starts a line of its own.
 *
 * The GUI (any task) calls qso_save/qso_del/qso_status and the read side;
 * the remote task, the card's owner, appends the queued records and does
 * the card reads (main.c card_poll -> qso_log_poll), so the GUI never
 * blocks on the card and nothing here keys or tunes. Records waiting for
 * the card sit in .bss (QSO_PEND at most): a full queue is an error the
 * caller is told, never a silent loss.
 *
 * The contact's id (APP_SHACKBOX_ID, a number that only rises) is given
 * here; at start the last id is found from the file's tail, never by
 * reading every record. */
#ifndef QSO_LOG_H
#define QSO_LOG_H

#include <stdint.h>
#include "shackbox_logj.h"

#define QSO_PEND      16        /* records (and status lines) waiting for the card at most */
#define QSO_LINE_MAX  512       /* one journal line (a normal contact is well under this) */
#define QSO_RECENT_N  8         /* contacts kept from the tail for the read side */

/* Save a contact. The caller fills @e's fields (call, time, mode, reports,
 * references, tsrc ...); its id and rev are set here (the next id, rev 0)
 * and @e->id is left as that id so the caller can remember it (for a later
 * edit or delete). Returns the id given (>0), or -1 when the queue is full
 * or the record will not fit a line (nothing queued; the caller tells the
 * operator). Any task. */
int qso_save(struct sbx_logj_entry *e);

/* Save a contact given as one ADIF record (a card app hands its contact
 * back this way; qso_log parses it and gives it the next id). @n bytes at
 * @adif, one record ending <EOR>. Returns the id (>0), or -1 (queue full,
 * not ready, or the record will not parse). Any task. */
int qso_save_adif(const char *adif, int n);

/* Mark a contact deleted: a deletion record with the same @id and @rev + 1
 * (the highest revision wins when the log is read). Returns 0, or -1 (queue
 * full, or @id is 0). */
int qso_del(uint32_t id, uint32_t rev);

/* A status line to BOOK\LOG.STA (uploads, confirmations): @service and
 * @state as in shackbox_logj.h, the day YYYYMMDD. Returns 0, or -1 (queue
 * full). Keeps LOG.ADI from growing with every status change. */
int qso_status(uint32_t id, uint32_t rev, int service, int state, uint32_t yyyymmdd);

/* ---- the read side for other pages (never blocks the GUI) ---- */

/* Contact @i back from the newest (0 = newest), from the tail cache the
 * remote task keeps: 1 and *@e filled (its strings point into @line, which
 * the caller lends, QSO_LINE_MAX bytes), or 0 if there is no such contact
 * or the cache is not ready. */
int qso_recent(int i, struct sbx_logj_entry *e, uint8_t *line, uint32_t cap);

/* "Worked this call before on this band and mode class?" answered without
 * blocking: ask once, then poll. @band is from sbx_logj_band_id, @class
 * 0 CW / 1 PHONE / 2 IMAGE / 3 DATA. The card read (CALLS.IDX, the sorted
 * call table) is done by the remote task over several polls. */
enum {
    QSO_WB_PENDING,     /* the answer is not ready yet */
    QSO_WB_NEVER,       /* the call is not in the table (never worked) */
    QSO_WB_WORKED,      /* worked before on this band and class */
    QSO_WB_NOT,         /* worked before, but not on this band and class */
    QSO_WB_UNKNOWN      /* the table is missing or stale: not known */
};
void qso_worked_ask(const char *call, int band, int class);
int qso_worked_answer(const char *call, int band, int class);

/* ---- the card's owner (the remote task) ---- */
void qso_log_poll(void);

struct qso_log_status {
    int pend;           /* records (and status lines) waiting */
    uint32_t written;   /* records appended since the start */
    uint32_t next_id;   /* the next id qso_save will give */
    int full;           /* the last qso_save/qso_del/qso_status was refused (queue full) */
    int error;          /* the last card error (E_ code), 0 none since */
    uint32_t seq;       /* bumped on every change above */
};
void qso_log_status(struct qso_log_status *s);

#endif
