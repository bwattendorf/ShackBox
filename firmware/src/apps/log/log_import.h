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

/* Empty the table (@n slots the caller lends). */
void imp_reset(struct imp_slot *t, uint32_t n);

/* Is a contact with this key already present (within 30 minutes)? If so
 * return 1 (a duplicate). Otherwise insert it and return 0 (a new contact).
 * @has_time 0 (the record has no usable time) never matches and is never
 * inserted: such a record is always kept. Returns 0 when the table is full
 * (the contact is kept; the caller may warn the dedup was not complete). */
int imp_seen(struct imp_slot *t, uint32_t n, uint32_t call_hash, int band, int cls,
             int64_t stamp, int has_time);

#endif
