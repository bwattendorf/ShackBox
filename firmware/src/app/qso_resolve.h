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

/* The one logbook can be 11 MB (50,000 contacts): too big for any buffer, so
 * it is resolved by reading the card twice through a small window. @rd reads
 * @n bytes at card offset @off into @dst as fat_read_at does: @off a
 * multiple of 512, @n too except the last part's, which ends with the file
 * (@dst has room for its whole sector), @dst 4-byte aligned; 0 on success,
 * non-zero on a card error (streaming then stops and says 1). @size is the
 * file's real length. @win (4-byte aligned, @wincap bytes, a multiple of
 * 512, larger than the biggest record by 516) is the caller's sliding
 * window; @slots the id table, sized from the file so it does not overflow.
 * The same bytes must come back on the second pass. */
typedef int (*qso_rd512)(void *user, uint32_t off, uint8_t *dst, uint32_t n);

/* Pass one, streamed: note every record's id/rev/del into @slots. Returns 1
 * if the table overflowed, the card failed or a record was larger than the window (the count
 * may then be low), else 0. */
int qso_rslv_scan_stream(void *user, qso_rd512 rd, uint32_t size,
                         uint8_t *win, uint32_t wincap,
                         struct qso_rslot *slots, uint32_t nslots);

/* Pass two, streamed: re-read the file and call @emit(rec, n, euser) for each
 * winning, non-deleted record (its bytes live in @win only until @emit
 * returns). Returns 1 if a record was larger than the window or the card
 * failed, else 0. */
int qso_rslv_feed_stream(void *user, qso_rd512 rd, uint32_t size,
                         uint8_t *win, uint32_t wincap,
                         const struct qso_rslot *slots, uint32_t nslots,
                         void (*emit)(const uint8_t *rec, uint32_t n, void *euser),
                         void *euser);

/* The same a window a call, for a task with other work to do between them:
 * qso_rslv_start() at byte @from (0, or the end of a whole record), then
 * qso_rslv_step() until it is not 1: 1 more to read, 0 done, -1 the card
 * failed (ask nothing more of it; start again later). @what: QSO_R_IDS is
 * pass one (@slots zeroed first), QSO_R_REVISED too, but notes only the
 * contacts that were edited or deleted -- enough for pass two, which keeps
 * an id it does not find, and a table a few contacts long instead of the
 * whole log's; QSO_R_EMIT is pass two; QSO_R_ALL emits every record, no
 * table. @flag: what went wrong so far; qso_rslv_end(): the offset just past
 * the last whole record (a torn tail is after it). */
enum qso_rpass { QSO_R_IDS, QSO_R_REVISED, QSO_R_EMIT, QSO_R_ALL };
#define QSO_R_FULL 1            /* more ids than the table holds */
#define QSO_R_BIG  2            /* a record larger than the window left out */
struct qso_rstream {
    uint32_t pos;               /* next 512-aligned card offset to read */
    uint32_t carry, base;       /* unconsumed bytes of a partial record, at win[base] */
    uint32_t skip;              /* bytes before @from in the first sector */
    int flag;
};
void qso_rslv_start(struct qso_rstream *t, uint32_t from);
int qso_rslv_step(struct qso_rstream *t, void *user, qso_rd512 rd, uint32_t size,
                  uint8_t *win, uint32_t wincap, struct qso_rslot *slots,
                  uint32_t nslots, enum qso_rpass what,
                  void (*emit)(const uint8_t *rec, uint32_t n, void *euser),
                  void *euser);
uint32_t qso_rslv_end(const struct qso_rstream *t);

/* The end (exclusive) of the ADIF record beginning at @s in @log[0..len),
 * just past its <EOR> and any trailing CR/LF; 0 if no complete record is
 * left (a torn tail). Fields are walked by their declared length, so a
 * "<EOR>" inside a field value is data. Lets a caller step records of any
 * buffer (the dedup feed walks each log file this way). */
uint32_t qso_rec_end(const uint8_t *log, uint32_t len, uint32_t s);

/* Read one record's APP_SHACKBOX_ID/REV/DEL (walking fields by length).
 * Returns 1 if it has an id (@id/@rev/@del filled), 0 if unnumbered. Lets the
 * export pick numbered contacts above a marker. @id/@rev/@del may be NULL. */
int qso_rec_id(const uint8_t *rec, uint32_t n, uint32_t *id, uint32_t *rev, int *del);

/* A set of 32-bit QSO signatures ((call, band, mode group, UTC day), the
 * same dupe key the entry card shows), open-addressed in memory the caller
 * lends, for counting one contact once across several log files. */
struct qso_seen {
    uint32_t *slots;    /* @words entries, 0 = empty */
    uint32_t words;
    uint32_t used;
};

/* Start empty over @mem[0..words) (each word a slot). */
void qso_seen_reset(struct qso_seen *s, uint32_t *mem, uint32_t words);

/* 1 if @sig was not there (now remembered), 0 if it was already present, or
 * if the set is full and @sig is new (a full set simply stops deduping, so
 * counts can be high, never low). Signature 0 is mapped to a fixed non-zero
 * value so it is stored like any other. */
int qso_seen_add(struct qso_seen *s, uint32_t sig);

#endif
