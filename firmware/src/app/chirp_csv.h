/* CHIRP's generic CSV both ways, for MENU > RADIO > MEMORY's IMPORT and EXPORT
 * (chirp_file.c does the card; docs/CHIRP.md). No card access and no
 * radio here, so the host tests run it (tests/test_chirp_csv.c).
 *
 * The format, from CHIRP's public user documentation (its CSV HowTo and
 * "Understanding CHIRP's columns" pages; CHIRP's code is not read): a
 * header row, Location its first column, the others found by name in any
 * order; values with commas or spaces in double quotes. Frequency and
 * Offset in MHz.
 *
 * Reading streams: bytes go in as they come off the card (chirp_rd_feed),
 * any number at a time, and each row comes out through a callback as soon
 * as it ends. Nothing holds the file; a field keeps its first
 * CHIRP_FIELD bytes.
 *
 * A ShackBox memory channel holds a frequency, a mode and a name
 * (memory.h), so of a CHIRP row only those are kept. What else the row
 * asks for is dropped and said (CHIRP_DROP_*): the repeater offset, the
 * tone squelch, the scan skip, the D-STAR calls. Power, TStep and Comment
 * are ignored: nothing in an imported row touches transmit settings. */
#ifndef CHIRP_CSV_H
#define CHIRP_CSV_H

#include <stdint.h>
#include "memory.h"

#define CHIRP_FIELD 24                  /* the bytes kept of a field */
#define CHIRP_COLS  40                  /* header columns looked at; more are ignored */
#define CHIRP_WHAT  12                  /* the bad value kept for the reason */

/* the columns CHIRP writes, in its order (CHIRP_C_LOCATION first) */
enum {
    CHIRP_C_NONE,                       /* a column we do not know */
    CHIRP_C_LOCATION, CHIRP_C_NAME, CHIRP_C_FREQUENCY, CHIRP_C_DUPLEX, CHIRP_C_OFFSET,
    CHIRP_C_TONE, CHIRP_C_RTONE, CHIRP_C_CTONE, CHIRP_C_DTCS, CHIRP_C_DTCSPOL, CHIRP_C_RXDTCS,
    CHIRP_C_CROSS, CHIRP_C_MODE, CHIRP_C_TSTEP, CHIRP_C_SKIP, CHIRP_C_POWER, CHIRP_C_COMMENT,
    CHIRP_C_URCALL, CHIRP_C_RPT1, CHIRP_C_RPT2, CHIRP_C_DVCODE,
    CHIRP_C_N
};

/* why a row was skipped */
enum {
    CHIRP_OK,
    CHIRP_W_LOCATION,                   /* not a number 1..MEM_N */
    CHIRP_W_FREQ,                       /* no frequency, or not one */
    CHIRP_W_RANGE,                      /* outside what the receiver covers */
    CHIRP_W_MODE,                       /* a mode the radio does not have */
    CHIRP_W_DUPLEX,                     /* not one of CHIRP's Duplex values */
    CHIRP_W_TONE,                       /* not one of CHIRP's Tone values */
    CHIRP_W_SKIP,                       /* not one of CHIRP's Skip values */
    CHIRP_W_REPEAT,                     /* a Location given before (chirp_file.c) */
    CHIRP_W_N
};

/* what a row asked for that the channel does not keep (bits) */
enum {
    CHIRP_DROP_OFFSET = 1 << 0,         /* Duplex +, - or split: the receive frequency kept */
    CHIRP_DROP_TXOFF  = 1 << 1,         /* Duplex off (transmit off): not kept */
    CHIRP_DROP_TONE   = 1 << 2,         /* Tone, TSQL, DTCS or Cross */
    CHIRP_DROP_SKIP   = 1 << 3,         /* Skip S or P */
    CHIRP_DROP_DSTAR  = 1 << 4,         /* URCALL, RPT1CALL, RPT2CALL, DVCODE */
    CHIRP_DROP_NAME   = 1 << 5,         /* the name cut, or characters left out */
    CHIRP_DROP_NARROW = 1 << 6,         /* NFM as FM (no narrow FM channel) */
};
#define CHIRP_DROPS 7

/* the reader's answer, at the end */
enum {
    CHIRP_R_OK,                         /* a header, Location first, Frequency among them */
    CHIRP_R_EMPTY,                      /* nothing in it */
    CHIRP_R_NOTCHIRP,                   /* the first row is not CHIRP's header */
};

struct chirp_row {
    int line;                           /* the file's line the row starts on, from 1 */
    int ch;                             /* 0..MEM_N-1; -1 if Location was bad */
    int why;                            /* CHIRP_OK or CHIRP_W_* */
    unsigned drops;                     /* CHIRP_DROP_*, when why is CHIRP_OK */
    char what[CHIRP_WHAT + 1];          /* the value that was wrong, cut */
    struct mem_ch c;                    /* when why is CHIRP_OK */
};

struct chirp_rd {
    int (*can_tune)(uint32_t hz);
    void (*row)(void *ctx, const struct chirp_row *r);
    void *ctx;
    int result;                         /* CHIRP_R_* so far */
    int started;                        /* past a BOM and the header */
    int bom;                            /* bytes of a UTF-8 BOM matched */
    int line, row_line;                 /* the line now; the row's first */
    int col, n_cols;                    /* the field now; the header's count */
    int len;                            /* its bytes so far (kept or not) */
    int quoted, quote_seen;             /* in quotes; a quote just seen in them */
    int any;                            /* the row has a non-blank byte */
    int cr;                             /* the last byte was CR (CRLF: one line) */
    uint8_t cols[CHIRP_COLS];           /* the header: each column's CHIRP_C_* */
    uint8_t have[CHIRP_C_N];            /* the header has it */
    uint8_t cut[CHIRP_C_N];             /* the field was longer than kept */
    uint8_t trail[CHIRP_C_N];           /* unquoted trailing blanks' start (trimmed) */
    char head[CHIRP_FIELD + 1];         /* a header field */
    char val[CHIRP_C_N][CHIRP_FIELD + 1];   /* the row's fields */
};

/* @rd ready for a file. @can_tune: 1 for a frequency the receiver covers
 * (radio_can_tune); @row: each row, with @ctx. */
void chirp_rd_init(struct chirp_rd *rd, int (*can_tune)(uint32_t hz),
                   void (*row)(void *ctx, const struct chirp_row *r), void *ctx);
/* @n bytes of the file, in order */
void chirp_rd_feed(struct chirp_rd *rd, const char *p, int n);
/* the file has ended (a last row without a line end): CHIRP_R_* */
int chirp_rd_end(struct chirp_rd *rd);

/* a row's reason, short ("location", "mode") */
const char *chirp_why_name(int why);
/* a dropped thing's name ("offset", "tone") for bit @i (0..CHIRP_DROPS-1) */
const char *chirp_drop_name(int i);

/* CHIRP's Frequency or Offset ("146.520000", "146.52", "146") as Hz:
 * 1, or 0 if it is not one (more than 6 decimals not 0, or past 9999 MHz) */
int chirp_parse_mhz(const char *s, uint32_t *hz);
/* CHIRP's Mode as RADIO_*: -1 if the radio has no such mode; *@narrow
 * set for NFM */
int chirp_parse_mode(const char *s, int *narrow);
/* RADIO_* as CHIRP's Mode */
const char *chirp_mode_name(int mode);

/* the header line (CRLF): its length, or -1 if it did not fit */
int chirp_format_header(char *out, int size);
/* channel @ch (0..MEM_N-1) as a row (CRLF): its length, or -1 */
int chirp_format_row(char *out, int size, int ch, const struct mem_ch *c);
/* the longest a row can be, for a buffer */
#define CHIRP_ROW_MAX 160

#endif
