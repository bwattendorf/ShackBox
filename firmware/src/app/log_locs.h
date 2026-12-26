/* The logbook's station locations (docs/LOGGING_DESIGN.md B5.3, B5.4 step 5):
 * \SHACKBOX\LOGS\BOOK\LOCS.TXT, up to 8 places the operator transmits from,
 * each with a name ("Home") and what an upload says of it: grid, state or
 * province, county, CQ and ITU zone, IOTA. A certificate's record (Cn.CRT,
 * cert_store.h) keeps the name only; who signs a log looks the place up here.
 *
 * A home's place is the operator's own business: nothing here is ever put
 * into the log (LOG.TXT) or the bug bundle (tools/bug_scrub.py refuses the
 * file), and no caller may do it either.
 *
 * The file is our own small text, for a PC's editor too: a "LOC name" line,
 * then that place's lines until the next LOC; # a comment. Unknown lines and
 * values that are not right are skipped.
 *
 * The first half is pure and host-tested (tests/test_log_locs.c); load and
 * save (log_locs_card.c) are for the task that owns the card. */
#ifndef LOG_LOCS_H
#define LOG_LOCS_H

#include <stdint.h>

#define LOG_LOCS_MAX   8
#define LOG_LOCS_FILE_MAX 2048          /* the file at its longest */
#define LOG_LOC_NAME   16               /* as cert_store.h CERT_PROFILE_MAX */

struct log_loc {
    char name[LOG_LOC_NAME];
    char grid[8];                       /* "FN42" or "FN42ab"; "" none */
    char state[4];                      /* "MA", a Canadian province "ON"; "" none */
    char county[32];                    /* as LoTW spells it, without the state: "Middlesex" */
    char iota[8];                       /* "NA-148" */
    uint8_t cqz, ituz;                  /* 1..40, 1..90; 0 not known */
};

/* @data (@len bytes) read into @out: how many places (0..LOG_LOCS_MAX) */
int log_locs_parse(const uint8_t *data, uint32_t len, struct log_loc out[LOG_LOCS_MAX]);
/* and written: the bytes, or -1 when @cap is too small */
int log_locs_write(const struct log_loc *l, int n, uint8_t *out, uint32_t cap);
/* the place named @name (capitals and small letters alike), or -1 */
int log_locs_find(const struct log_loc *l, int n, const char *name);
/* @one put in place of the one of its name, else added: 0, or -1 all taken */
int log_locs_put(struct log_loc *l, int *n, const struct log_loc *one);

/* each field as typed, checked and put into its form: 1 taken, 0 not right
 * and left as it was. "" clears it. */
int log_loc_set_name(struct log_loc *l, const char *t);
int log_loc_set_grid(struct log_loc *l, const char *t);         /* "fn42AB": "FN42ab" */
int log_loc_set_state(struct log_loc *l, const char *t, int32_t dxcc);  /* one of the entity's */
int log_loc_set_county(struct log_loc *l, const char *t);       /* "MIDDLESEX": "Middlesex" */
int log_loc_set_iota(struct log_loc *l, const char *t);         /* "na148": "NA-148" */
int log_loc_set_cqz(struct log_loc *l, const char *t);
int log_loc_set_ituz(struct log_loc *l, const char *t);

/* what a state is called in entity @dxcc */
enum { LOG_LOC_NO_STATES, LOG_LOC_STATE, LOG_LOC_PROVINCE };
int log_loc_state_kind(int32_t dxcc);
/* the usual zones of @state in @dxcc (0: not one for the whole of it): 1, or
 * 0 no such state. A starting point for the operator to confirm. */
int log_loc_state_zones(int32_t dxcc, const char *state, uint8_t *cq, uint8_t *itu);

/* the card's file: how many places (0 none, or no file), or an E_ code */
int log_locs_load(struct log_loc out[LOG_LOCS_MAX]);
int log_locs_save(const struct log_loc *l, int n);      /* 0, or an E_ code */

#endif
