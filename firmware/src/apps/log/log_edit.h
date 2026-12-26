/* LOG.BIN's edit core: an editable copy of one contact, and the record bytes
 * a correction or a deletion appends to the one logbook. Pure (no card, no
 * screen, nothing keys): the card driver reads the winning record off the
 * card, loads it here, the screen edits fields, and the driver serialises the
 * result and APPENDS it to BOOK\LOG.ADI — never a rewrite in place. A
 * correction is the whole record again at the next revision; a deletion is a
 * record with APP_SHACKBOX_DEL (docs/LOGGING_DESIGN.md C1.1). Host-tested
 * (tests/test_log_edit.c). */
#ifndef LOG_EDIT_H
#define LOG_EDIT_H

#include <stdint.h>
#include "shackbox_logj.h"

/* every field is kept so a correction never loses one; the editable fields
 * (log_edit_field) point into these, the rest ride along unchanged. */
struct log_edit {
    uint32_t id;                /* the contact's number (kept across revisions) */
    uint32_t rev;               /* the loaded revision; a write uses rev + 1 */
    uint32_t date;              /* YYYYMMDD */
    uint32_t time;              /* HHMMSS */
    uint32_t freq_hz;
    uint32_t freq_rx_hz;
    uint32_t dxcc;
    char tsrc;                  /* time source G/N/H/M, kept */
    uint8_t conf;               /* confirmations, kept */
    char call[16];
    char mode[12];
    char submode[12];
    char rst_sent[8];
    char rst_rcvd[8];
    char name[24];
    char grid[10];
    char state[8];
    char their_park[16];
    char my_park[16];
    char their_sota[16];
    char my_sota[16];
    char their_wwff[16];
    char my_wwff[16];
    char prop_mode[12];
    char sat_name[16];
    /* TX_PWR (the operator's own transmit power) is not carried: a receive-only
     * card app may not name a "tx" field (tools/test_tx_paths.py). A correction
     * keeps every other field; the earlier revision still holds TX_PWR. */
    char station_callsign[16];
    char operator_call[16];
    char my_grid[10];
    char my_state[8];
    char comment[48];
};

/* the fields the correct screen offers; the rest of the record is preserved */
enum log_edit_field {
    LE_CALL, LE_DATE, LE_TIME, LE_FREQ, LE_MODE, LE_SUBMODE,
    LE_RST_S, LE_RST_R, LE_GRID, LE_NAME, LE_STATE,
    LE_THEIR_PARK, LE_THEIR_SOTA, LE_THEIR_WWFF, LE_COMMENT,
    LE_N
};

enum { LE_KIND_TEXT, LE_KIND_CALL, LE_KIND_DIGITS };

/* describe a field for the screen: its label (a STR_ id), how it is typed,
 * and the longest it may be. */
struct log_edit_fdesc {
    int str_id;                 /* the field's label */
    int kind;                   /* LE_KIND_* */
    int max;                    /* most characters */
};
const struct log_edit_fdesc *log_edit_fdesc(enum log_edit_field f);

/* Load the winning record @rec[0..n) (one ADIF record) into @d. 1 if it is a
 * contact (a call), 0 if not (a deletion or junk). Every field is copied. */
int log_edit_load(const uint8_t *rec, uint32_t n, struct log_edit *d);

/* The field's current text into @out (for the editor's "initial"). Numbers
 * come out as plain digits (date 8, time up to 6, freq in Hz). */
void log_edit_get(const struct log_edit *d, enum log_edit_field f, char *out, int cap);

/* Set the field from edited @text. Digit fields parse; a bad number is
 * ignored (the old value stays). Text is copied, bounded by the field. */
void log_edit_set(struct log_edit *d, enum log_edit_field f, const char *text);

/* Serialise the corrected record (same id, rev + 1, every field) into @out.
 * Returns the length, or -1 if it would not fit. The bytes are ready to
 * fat_append to LOG.ADI; the writer never rewrites the file. */
int log_edit_record(const struct log_edit *d, uint8_t *out, uint32_t cap);

/* Serialise a deletion record for contact @id at @rev (writes rev + 1 with
 * APP_SHACKBOX_DEL). Returns the length, or -1. No fields but the id. */
int log_edit_delete_record(uint32_t id, uint32_t rev, uint8_t *out, uint32_t cap);

/* Serialise an imported contact as a fresh record: the given @id, revision 0,
 * every field the draft holds. Returns the length, or -1. (The LOG app's
 * import gives each kept record the next id.) */
int log_edit_import_record(const struct log_edit *d, uint32_t id, uint8_t *out, uint32_t cap);

#endif
