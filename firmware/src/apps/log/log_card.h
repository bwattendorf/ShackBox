/* LOG.BIN's card driver: reads the one logbook (BOOK\LOG.ADI) off the card
 * in the remote task (never the GUI, never all in memory) and keeps a
 * snapshot the page draws. Browse only here; edit, export and import are
 * their own steps. Nothing keys or tunes. */
#ifndef LOG_CARD_H
#define LOG_CARD_H

#include <stdint.h>
#include "log_browse.h"
#include "log_edit.h"
#include "log_search.h"

#define LOG_VIS 10                      /* contacts shown at once */

enum log_state {
    LGB_IDLE,
    LGB_READING,                        /* a pass over the log is under way */
    LGB_READY,                          /* the page is filled */
    LGB_NOLOG,                          /* no BOOK\LOG.ADI on the card */
    LGB_NOMEM,                          /* no RAM lent for the id table */
    LGB_ERROR,                          /* a card error (snap.err says which) */
};

struct log_snap {
    int state;                          /* enum log_state */
    uint32_t total;                     /* winning, non-deleted contacts */
    uint32_t top;                       /* newest-first number of the top visible row */
    uint32_t n;                         /* rows in page[] (newest first) */
    struct log_row page[LOG_VIS];
    uint8_t truncated;                  /* more ids than the table held: counts may be low */
    char err[48];
};

void log_start(void);                   /* the card task: lend memory, read the newest page */
void log_poll(void);                    /* step a little each call */
int log_busy(void);                     /* 1 while a pass is under way */
void log_leaving(void);
void log_snap_get(struct log_snap *s);  /* copy the snapshot (any task) */
void log_scroll(int rows);              /* move the view by @rows (+ older, - newer) */
void log_rescan(void);                  /* read the log again */

/* correct a contact (append a new revision) and delete one (append a deletion
 * record); never a rewrite in place. The status walks LE_FINDING -> LE_READY
 * (edit the draft) -> LE_WRITING -> LE_DONE, or LE_FAIL. */
enum { LGE_IDLE, LGE_FINDING, LGE_READY, LGE_WRITING, LGE_DONE, LGE_FAIL };
int log_correct_begin(uint32_t id);     /* read the winning record into the draft */
struct log_edit *log_edit_draft(void);  /* the draft the screen edits when READY */
int log_edit_status(void);              /* LGE_* */
void log_edit_clear(void);              /* leave the editor without saving */
int log_correct_commit(void);           /* save the draft as a new revision */
int log_delete(uint32_t id, uint32_t rev);  /* append a deletion record */

/* export the one logbook in a format (SBX_LOGJ_EXPORT_* from shackbox_logj.h)
 * for a date range; one file per format in \SHACKBOX\LOGS. Watch
 * log_edit_status() for LGE_DONE/LGE_FAIL; log_export_count() is how many
 * contacts the file holds. The log is read, never changed. */
int log_export_begin(int fmt, uint32_t from, uint32_t to);
uint32_t log_export_count(void);

/* import every ADIF file in \SHACKBOX\LOGS\IMPORT (whole log): new contacts
 * are appended, a contact already in the log (or a copy earlier in the same
 * import) is skipped, a record with no call is skipped and counted. The same
 * file imported twice adds nothing. Watch log_edit_status(); the counts are: */
int log_import_begin(void);
int log_import_awards_begin(void);      /* "awards only": AWDLOG.ADI, not the browsable log */
uint32_t log_import_count(void);        /* contacts added */
uint32_t log_import_skipped(void);      /* duplicates skipped */
uint32_t log_import_bad(void);          /* records with no call */
uint32_t log_import_unchecked(void);    /* kept but not dedup-checked (set full) */

/* back up the one logbook: a verbatim dated copy (BOOK\Lyymmdd.ADI, dated
 * from the newest contact) so nothing is lost before a tidy or an edit; the
 * log is read, never changed. Watch log_edit_status() for LGE_DONE/LGE_FAIL. */
int log_backup_begin(void);

/* tidy the one logbook (docs/LOGGING_DESIGN.md C1.1): write the winning,
 * non-deleted revisions to BOOK\LOG.NEW, check it, then rename LOG.ADI ->
 * LOG.BAK and LOG.NEW -> LOG.ADI, so a power cut at any step leaves at least
 * one whole file (recovery finishes it at the next start). The search caches
 * (LOG.IDX, CALLS.IDX) are invalidated so they are never stale. Watch
 * log_edit_status(); log_tidy_kept() is how many contacts the tidy wrote. */
int log_tidy_begin(void);
uint32_t log_tidy_kept(void);

/* run at start (and when the app opens): finish an interrupted tidy or
 * restore the backup so BOOK\LOG.ADI is whole, losing no contact. Returns a
 * TDY_* action mask that was carried out (0 if nothing was needed). */
int log_recover(void);

/* search: set (or clear, @f NULL) the filter and re-list; the page shows only
 * matching contacts. The id table is re-used, so no extra scan of the card. */
void log_search_set(const struct log_filter *f);
void log_filter_get(struct log_filter *f);      /* the current filter */
int log_filter_on(void);                        /* 1 when a search is active */

#endif
