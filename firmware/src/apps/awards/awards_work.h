/* AWARDS.BIN's engine: award progress from the radio's own ADIF log, and an
 * ADIF export of the contacts since a marker. The log is only ever READ
 * (never written); the export and its marker are the app's own files.
 *
 * awards_work.c is the testable core (tests/test_awards_app.c): it owns the
 * tracker in caller-lent memory and the kept copy of the main log's text,
 * and wraps shackbox_awards.h / shackbox_logsync.h. awards_card.c, the
 * firmware only, lends it the memory, reads the card and writes the export.
 *
 * No radio, no transmit, no Wi-Fi: the engine reads a file and counts. */
#ifndef AWARDS_WORK_H
#define AWARDS_WORK_H

#include <stdint.h>
#include "shackbox_awards.h"
#include "shackbox_logsync.h"

/* How the scan is going (aw_snap.state). */
enum aw_state {
    AW_IDLE,                            /* nothing read yet */
    AW_READING,                         /* a file is being streamed through */
    AW_DONE,                            /* every log read: the counts are ready */
    AW_NOLOG,                           /* no log file on the card */
    AW_NOMEM,                           /* no RAM lent for the tracker */
    AW_ERROR,                           /* a card error (aw_snap.err says which) */
};

/* How the export is going (aw_export_state). */
enum aw_exp {
    AWX_IDLE,
    AWX_RUNNING,
    AWX_DONE,
    AWX_NONE,                           /* nothing new to export */
    AWX_ERROR,
};

/* A snapshot the gui task reads; the card task fills it. The counts
 * themselves are read with aw_core_* once the state is AW_DONE (the
 * tracker is not written after that until a fresh scan). */
struct aw_snap {
    int state;                          /* enum aw_state */
    uint32_t counted, skipped;          /* contacts that counted, and that did not */
    uint32_t overflow;                  /* items that did not fit (counts then low) */
    uint32_t logs;                      /* log files read */
    int have_table;                     /* a prefix table (CTY.CSV) is loaded */
    uint32_t table_entities;
    uint32_t table_err_line;            /* >0: CTY.CSV had a bad line here */
    int table_err_kind;                 /* its kind (sbx_awards_table_load) */
    uint32_t marker;                    /* contacts up to this number already exported */
    uint32_t to_export;                 /* numbered contacts above the marker */
    char log_src[40];                   /* where the main log was read from */
    uint8_t log_truncated;              /* BOOK\LOG.ADI was too big to read whole: counts may be low */
    char err[48];                       /* a card error, for the screen */
};

/* ---- the testable core (awards_work.c) ---- */

/* Start fresh in the lent memory: the tracker init, every count zero.
 * 0, or -1 if the memory is too small (work_len < aw_core_work_size()). */
int aw_core_reset(void *work, uint32_t work_len);
uint32_t aw_core_work_size(void);

/* The kept copy of the main (numbered) log's ADIF text, for the export;
 * len 0 clears it. The buffer must stay put while it is set. */
void aw_core_set_log(const uint8_t *text, uint32_t len);

/* Load the operator's Country Files cty.csv as the prefix table into the
 * lent index memory. Returns and errors as sbx_awards_cty_load. */
int aw_core_table_load(const uint8_t *cty, uint32_t cty_len, int exact, void *mem,
                       uint32_t mem_len, uint32_t *err_line, int *err_kind);
uint32_t aw_core_table_size(const uint8_t *cty, uint32_t cty_len, int exact);
int aw_core_have_table(void);
uint32_t aw_core_table_entities(void);

/* Stream a chunk of ADIF (whole records) through the tracker; records read. */
uint32_t aw_core_feed(const uint8_t *text, uint32_t len);

/* Start the "count a contact once across files" set over @mem (@words
 * 32-bit slots the caller lends). Clears it; words 0 turns deduping off. */
void aw_core_dedup_reset(uint32_t *mem, uint32_t words);

/* Like aw_core_feed, but skip any record whose (call, band, mode group, UTC
 * day) signature was already fed since the last aw_core_dedup_reset, so a
 * contact logged in BOTH the one logbook and an old file (APPLOG, a POTA day
 * file, the emergency log) counts once. Returns the records actually fed. */
uint32_t aw_core_feed_once(const uint8_t *text, uint32_t len);

/* Reads once a scan is done (the tracker is not written meanwhile). */
void aw_core_totals(uint32_t *counted, uint32_t *skipped, uint32_t *overflow);
uint32_t aw_core_count(uint32_t award, uint32_t slot, int confirmed);
uint32_t aw_core_goal(uint32_t award, uint32_t slot);
uint32_t aw_core_dxcc_count(uint32_t slot, int confirmed, int deleted);
/* The nth item still needed for @award in @slot, into @out (DXCC: the
 * entity's name, no table needed; WAS: a state; WAZ: a zone). 1 if there
 * is an nth, 0 past the end. */
int aw_core_needed(uint32_t award, uint32_t slot, int confirmed, uint32_t n, char *out,
                   uint32_t cap);

/* Numbered contacts above @since in the kept log. @scratch (@cap bytes,
 * at least one record, e.g. 2 KiB) is used and left unspecified. */
uint32_t aw_core_to_export(uint32_t since, uint8_t *scratch, uint32_t cap);
/* One export chunk of the kept log into @out: contacts numbered above
 * @since, whole records, as many as fit. *@through is the last number
 * written, *@remaining those still above it, *@bytes the bytes written.
 * Returns the records written, or -1 and *@err an ExportError-ish code
 * (-2 buffer too small, -1 duplicate number, -3 out of order). */
int aw_core_export(uint32_t since, uint8_t *out, uint32_t cap, uint32_t *through,
                   uint32_t *remaining, uint32_t *bytes, int *err);

/* ---- the card driver (awards_card.c, firmware only) ---- */

void aw_start(void);                    /* the card task: lend memory, begin reading */
void aw_poll(void);                     /* step the reader/export a little each call */
int aw_busy(void);                      /* 1 while the export file is being written */
void aw_leaving(void);                  /* stop and close */
void aw_snap(struct aw_snap *s);        /* copy the snapshot (any task) */
void aw_rescan(void);                   /* read the logs again (a key on the page) */
void aw_export_begin(void);             /* write EXPORT.ADI of the contacts since the marker */
int aw_export_state(uint32_t *records, uint32_t *remaining); /* enum aw_exp */

#endif
