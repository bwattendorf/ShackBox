/* A list of DMR IDs as CSV, a byte at a time: RadioID.net's user.csv, which
 * the operator downloads (docs/SERVICES.md: ShackBox never fetches, ships or
 * mirrors it). Its first line names the columns; they are found by name, in
 * any order: the ID and the call sign must be there, the first name, city,
 * state and country may be. Every other column is passed over, the last name
 * too. Fields between quotes ("a, ""b""") are taken as CSV has them, but a
 * line's end always ends the record: a stray quote costs one line, not the
 * rest of the file. No card, no radio, nothing kept: tests/test_ids_make.c. */
#ifndef IDS_CSV_H
#define IDS_CSV_H

#include <stdint.h>

#define IDS_CSV_COLS 24                 /* columns past these are passed over */
#define IDS_ID_MAX   9999999u           /* an ID has 7 digits at most */

/* a record, its texts cut (between letters) to what struct ids_info (ids.h)
 * holds, always whole UTF-8, no control characters */
struct ids_rec {
    uint32_t id;
    char call[16], name[48], city[40], state[32], country[32];
};

struct ids_csv {
    uint8_t map[IDS_CSV_COLS];          /* what each column is */
    uint8_t sep;                        /* , ; or a tab, as the first line has it; 0 before it */
    uint8_t quote;                      /* 1 in quotes, 2 after a quote in them */
    uint8_t head;                       /* the first line is not done */
    uint8_t any;                        /* this line has something */
    uint8_t bom;                        /* bytes of a byte order mark passed */
    int col, n, seen;
    char field[160];
    uint32_t lines, skipped;            /* lines with something on them but the first; those not a record */
    struct ids_rec rec;
};

void ids_csv_begin(struct ids_csv *c);
/* the next byte: 1 a record is whole (c->rec, until the next call), 0 not
 * yet, -1 the first line has not the two columns (nothing more is read) */
int ids_csv_byte(struct ids_csv *c, uint8_t b);
/* the file's end: as ids_csv_byte, for a last line without an end */
int ids_csv_end(struct ids_csv *c);

#endif
