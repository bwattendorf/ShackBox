/* Winning-non-deleted resolution of the one logbook (BOOK\LOG.ADI) in a
 * buffer the caller already holds, the same rule crates/logbook::merge uses:
 * the highest APP_SHACKBOX_REV of an id wins, and if that winning revision
 * is a deletion (APP_SHACKBOX_DEL) the contact is gone. An unnumbered record
 * (no APP_SHACKBOX_ID, id 0) is always kept.
 *
 * It lets AWARDS and the station page read BOOK\LOG.ADI counting each
 * contact once at its latest revision and not counting a deleted one, with
 * no second buffer: pass one fills a small id table the caller lends, pass
 * two feeds only the winning, non-deleted records (their bytes point into
 * the caller's buffer). Pure: no RTOS, no card, no screen, nothing keys. */
#ifndef QSO_RESOLVE_H
#define QSO_RESOLVE_H

#include <stdint.h>

/* One id's slot in the caller-lent table (open addressing on the id). */
struct qso_rslot {
    uint32_t id;    /* 0 = empty */
    uint32_t rev;   /* the highest revision seen for this id */
    uint8_t used;
    uint8_t deleted; /* the highest-revision record for this id is a deletion */
};

/* Pass one: scan the journal text @log[0..len) (ADIF, records ended <EOR>)
 * into @slots[0..nslots). An incomplete tail (no closing <EOR>) is left out.
 * Returns 0, or 1 if the table overflowed (more ids than it holds; the
 * caller tells the operator the result may be low). nslots should be larger
 * than the number of distinct numbered ids, kept under ~80 % full. */
int qso_rslv_scan(const uint8_t *log, uint32_t len,
                  struct qso_rslot *slots, uint32_t nslots);

/* Would record @rec[0..n) (one ADIF record) be kept: it is unnumbered
 * (id 0), or its (id, rev) is the winning, non-deleted revision in @slots.
 * An id not found in @slots (dropped by an overflow in pass one) is kept, so
 * an overflow never silently loses a contact. */
int qso_rslv_keep(const uint8_t *rec, uint32_t n,
                  const struct qso_rslot *slots, uint32_t nslots);

/* Both passes: scan @log into @slots, then call @emit(rec, n, user) for each
 * winning, non-deleted record (its bytes are a slice of @log ending with
 * <EOR>). Returns 1 if the table overflowed in pass one, else 0. */
int qso_rslv_feed(const uint8_t *log, uint32_t len,
                  struct qso_rslot *slots, uint32_t nslots,
                  void (*emit)(const uint8_t *rec, uint32_t n, void *user),
                  void *user);

#endif
