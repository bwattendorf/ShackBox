/* ACARS's pure parts (acars_msg.c), no FreeRTOS or LVGL, so the host
 * test (tests/test_acars_msg.c) can take them apart:
 *
 * - the messages heard: a list of the newest ACARS_LIST, their texts in
 *   one arena of ACARS_ARENA bytes (the oldest dropped to make room);
 * - a message as the list's row and as the reader's lines;
 * - the card's record of a message (appended to ACARS.TXT, acars_rx.c),
 *   and when the file is full and goes to ACARS1.TXT (the older part
 *   replaced: the two together stay under 2 x ACARS_FILE_MAX).
 *
 * The decoder (shackbox-modes, include/shackbox_acars.h) gives a message's
 * registration, flight, label and text, whether its block check (BCS)
 * passed, and a position for labels H1 and 20, read with a scaling that
 * is UNCONFIRMED: shown and written as text, marked so, never plotted.
 *
 * Receive only: nothing here keys or transmits. */
#ifndef ACARS_MSG_H
#define ACARS_MSG_H

#include <stdint.h>

#define ACARS_LIST     40               /* messages kept while the page is open */
#define ACARS_ARENA    8192             /* bytes of text for all of them */
#define ACARS_TEXT     880              /* one message's text at most (the decoder's SBX_ACARS_TEXT_MAX) */
#define ACARS_FILE_MAX (256u * 1024u)   /* ACARS.TXT at most; then it becomes ACARS1.TXT */
#define ACARS_RECORD   (ACARS_TEXT + ACARS_TEXT / 8 + 240)  /* a record: the text, CR LF, its head and tail */

struct acars_entry {
    char reg[8];                        /* registration, NUL-ended ("" none) */
    char flight[8];                     /* flight id (downlinks), "" none */
    char label[3];                      /* e.g. "H1" */
    char mode;                          /* '2' .. */
    char block_id;                      /* '0'..'9' downlink, letters uplink */
    uint8_t bcs_ok;                     /* every block passed the BCS */
    uint8_t complete;                   /* ended with ETX */
    uint8_t has_pos;                    /* lat/lon below set (UNCONFIRMED scaling) */
    uint8_t cut;                        /* the text was longer than kept */
    uint8_t pad;
    uint16_t parity_errors;
    uint16_t len;                       /* text bytes in the arena */
    uint16_t off;                       /* where in the arena */
    uint16_t pos_at;                    /* the raw position's place in the text (has_pos) */
    uint16_t date, time;                /* when heard, FAT format; date 0 unknown */
    int32_t lat_mdeg, lon_mdeg;         /* thousandths of a degree, N and E + (UNCONFIRMED) */
    uint32_t hz;                        /* the frequency it was heard on */
    uint32_t id;                        /* counts every message added */
};

struct acars_list {
    struct acars_entry e[ACARS_LIST];   /* oldest first */
    int n;
    uint32_t next_id;
    uint16_t used;                      /* arena bytes in use */
    char arena[ACARS_ARENA];
};

void acars_list_clear(struct acars_list *l);
/* a message in (@e's text fields; len, off, id and cut set here), its text
 * (@len bytes, not NUL-ended) cut to ACARS_TEXT; the oldest dropped until
 * it fits. Returns its index (always n - 1). */
int acars_list_add(struct acars_list *l, const struct acars_entry *e, const char *text, int len);
/* the index of the message with this id, -1 if it has been dropped */
int acars_list_find(const struct acars_list *l, uint32_t id);
const char *acars_list_text(const struct acars_list *l, int i);    /* not NUL-ended: e[i].len */

/* a text (@len bytes) as one line: control characters as spaces, runs
 * of them as one; into @out (@cap bytes, NUL-ended, cut to fit) */
void acars_flat(char *out, int cap, const char *text, int len);
/* the list's row: "HH:MM REG FLIGHT LB text..." ("--:--" with no clock),
 * "BCS!" in front of the text when the check failed */
void acars_row(char *out, int cap, const struct acars_entry *e, const char *text);
/* the position as text, "43.312N 123.174W"; "" if none */
void acars_pos_text(char *out, int cap, const struct acars_entry *e);

/* The reader: the text made fit for the screen, in place (a CR LF line
 * end as LF, a CR alone as a space, other control characters as dots);
 * then where its row @row starts, a row being a line (an empty one too),
 * or ACARS_ROW characters of a long one (about the reader's width); 0 if
 * the text has no row @row. */
#define ACARS_ROW 60
void acars_reader_text(char *s);
const char *acars_reader_row(const char *s, int row);

/* the card's record into @out (@cap bytes): a head line (when, where,
 * registration, flight, label, block, the BCS), the text with CR LF line
 * ends, the position (marked unconfirmed, with its raw text) if any, and
 * an empty line. Returns the length; the text is cut to fit. */
int acars_file_text(char *out, int cap, const struct acars_entry *e, const char *text);
/* 1: a file of @size bytes is to become ACARS1.TXT before @add more are
 * appended (it would pass ACARS_FILE_MAX; an empty one never) */
int acars_rotate_due(uint32_t size, uint32_t add);

/* the ACARS channels the page offers (MHz x 1e6), and their count */
extern const uint32_t acars_chan_hz[];
#define ACARS_CHANS 6

#endif
