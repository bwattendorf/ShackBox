/* Resolving the one logbook's revisions when a reader counts it
 * (docs/LOGGING_DESIGN.md C1, the AWARDS and station-page readers): a
 * contact is one APP_SHACKBOX_ID, and the line with the highest
 * APP_SHACKBOX_REV wins; if that winning line is a deletion the contact
 * does not count; and a contact that appears again (a copy in an older
 * file, or twice in one file) counts once.
 *
 * This is the pure, allocation-free core of that rule, over memory the
 * caller lends, so it is host-tested (tests/test_log_merge.c) with no
 * card, FFI or radio. It works on (id, rev, deleted) events, which the
 * reader pulls from each ADIF record with sbx_logj_read (shackbox_logj.h);
 * nothing here parses ADIF or touches a file.
 *
 * Two passes over the records:
 *   pass 1  lm_note(id, rev, deleted) for every record, to learn each id's
 *           winning revision and whether it is a deletion;
 *   pass 2  lm_keep(id, rev, deleted) for every record, 1 if THIS record is
 *           the one to count (the winner, not deleted, not already taken).
 * An unnumbered record (id == 0) is its own contact: it is never tracked,
 * and lm_keep keeps it whenever it is not itself a deletion.
 *
 * A reader of several files calls lm_note over them all, then lm_keep over
 * them all; lm_keep's "already taken" flag makes a copy in a second file
 * count once. lm_seen(id) tells a reader an id was met, for its own skips.
 *
 * Memory: the caller lends a byte buffer; lm_cap() turns a byte size into
 * the number of ids it can hold. If more ids than that are met, lm_overflow
 * is set and the counts are low: the reader says "the log is too big to
 * count in full" rather than counting a wrong number. */
#ifndef LOG_MERGE_H
#define LOG_MERGE_H

#include <stdint.h>

struct log_merge {
    uint8_t *slots;         /* lent: cap entries of LM_ENTRY bytes */
    uint32_t cap;           /* ids it can hold */
    uint32_t n;             /* ids held */
    int overflow;           /* 1 once an id did not fit */
};

#define LM_ENTRY 12         /* id(4) rev(4) deleted(1) taken(1) pad(2) */

/* The most ids a buffer of @bytes can hold. */
uint32_t lm_cap(uint32_t bytes);

/* Start fresh over the lent buffer (@bytes). */
void lm_reset(struct log_merge *m, uint8_t *mem, uint32_t bytes);

/* Pass 1: note one record. id == 0 is ignored (unnumbered). For a tracked
 * id the highest rev seen wins; at equal rev a deletion wins (a contact
 * revised and deleted at the same rev stays deleted). If a new id does not
 * fit, overflow is set and the id is not tracked. */
void lm_note(struct log_merge *m, uint32_t id, uint32_t rev, int deleted);

/* Pass 2: 1 if THIS record is the one to count.
 *   id == 0: kept when it is not itself a deletion (every unnumbered,
 *            non-deletion record counts; the caller dedups those itself if
 *            it must).
 *   id  > 0: kept when rev is the id's winning rev, the winner is not a
 *            deletion, and this id has not been taken yet (so a copy in
 *            another file, or a repeat at the winning rev, counts once).
 *            An id that overflowed pass 1 is not kept (it is uncounted; the
 *            overflow flag tells the caller the total is low).
 * Call lm_note over every record of every file before any lm_keep. */
int lm_keep(struct log_merge *m, uint32_t id, uint32_t rev, int deleted);

/* 1 if @id was met in pass 1 (and fit), for a reader's own skipping. */
int lm_seen(const struct log_merge *m, uint32_t id);

/* 1 if some id did not fit (counts are low). */
int lm_overflow(const struct log_merge *m);

/* Tracked ids held (for tests and reports). */
uint32_t lm_ids(const struct log_merge *m);

#endif /* LOG_MERGE_H */
