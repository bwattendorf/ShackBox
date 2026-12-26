/* LOG.BIN's import dedup: a bounded, open-addressed hash set of the contacts
 * already in the one logbook, keyed as crates/logbook's same_import (call,
 * band, mode class, times within 30 minutes). The card driver fills it from a
 * scan of LOG.ADI and from each record it keeps, so an imported record that
 * matches one already there is skipped and the same file imported twice adds
 * nothing. Pure (no card, no screen, nothing keys). Host-tested
 * (tests/test_log_import.c). */
#ifndef LOG_IMPORT_H
#define LOG_IMPORT_H

#include <stdint.h>

struct imp_slot {
    uint32_t call_hash;
    int64_t stamp;              /* linear seconds (sbx_logj_import_key) */
    int16_t band;
    int16_t cls;
    uint8_t used;
};

/* imp_seen's result. */
enum {
    IMP_NEW = 0,                /* not present: now stored (keep the contact) */
    IMP_DUP = 1,                /* the same contact within 30 minutes (skip) */
    IMP_FULL = 2,               /* the table is full: not checked (keep, warn) */
};

/* Empty the table (@n slots the caller lends). */
void imp_reset(struct imp_slot *t, uint32_t n);

/* Is a contact with this key already present (within 30 minutes)?
 *   IMP_DUP  a duplicate (within 30 minutes): the caller skips it.
 *   IMP_NEW  not present: it is inserted; the caller keeps it.
 *   IMP_FULL the table is full, so the contact could not be checked or
 *            stored: the caller keeps it AND counts it as not checked, so
 *            the screen can warn that at this size duplicates may get
 *            through. @has_time 0 (no usable time) is never a duplicate and
 *            never stored: it returns IMP_NEW (always kept). */
int imp_seen(struct imp_slot *t, uint32_t n, uint32_t call_hash, int band, int cls,
             int64_t stamp, int has_time);

#endif
