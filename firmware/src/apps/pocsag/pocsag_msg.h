/* POCSAG's pure parts (pocsag_msg.c), no FreeRTOS or LVGL, so the host
 * test (tests/test_pocsag_msg.c) can take them apart:
 *
 * - the pages heard: a list of the newest POCSAG_LIST, their texts in one
 *   arena of POCSAG_ARENA bytes (the oldest dropped to make room);
 * - the address (RIC) filter: 0 lets every page through;
 * - a page as the list's row and as the reader's text;
 * - the card's record of a page (appended to POCSAG.TXT, pocsag_rx.c),
 *   and when the file is full and goes to POCSAG1.TXT (the older part
 *   replaced: the two together stay under 2 x POCSAG_FILE_MAX).
 *
 * The decoder (shackbox-modes, include/shackbox_pocsag.h) gives a page's
 * address (RIC, 21 bits), its function bits (0..3), its kind (tone only,
 * numeric, alphanumeric), the bit rate it came at, the text, and how many
 * codewords it put right or could not.
 *
 * Receive only: nothing here keys or transmits. */
#ifndef POCSAG_MSG_H
#define POCSAG_MSG_H

#include <stdint.h>

#define POCSAG_LIST     40              /* pages kept while the page is open */
#define POCSAG_ARENA    6144            /* bytes of text for all of them */
#define POCSAG_TEXT     240             /* one page's text at most (the decoder's SBX_POCSAG_TEXT - 1) */
#define POCSAG_RIC_MAX  2097151u        /* 21 bits */
#define POCSAG_FILE_MAX (256u * 1024u)  /* POCSAG.TXT at most; then it becomes POCSAG1.TXT */
#define POCSAG_RECORD   (POCSAG_TEXT + 160)    /* a record: its head line, the text, CR LFs */

enum { POCSAG_TONE, POCSAG_NUMERIC, POCSAG_ALPHA };     /* the decoder's kind */

struct pocsag_entry {
    uint32_t ric;                       /* the pager's address */
    uint32_t hz;                        /* the frequency it was heard on */
    uint32_t id;                        /* counts every page added */
    uint16_t baud;                      /* 512, 1200 or 2400 */
    uint16_t len;                       /* text bytes in the arena */
    uint16_t off;                       /* where in the arena */
    uint16_t date;                      /* when heard, FAT format; 0 unknown */
    uint8_t hh, mm, ss;                 /* UTC, with date */
    uint8_t function;                   /* 0..3 */
    uint8_t kind;                       /* POCSAG_TONE .. POCSAG_ALPHA */
    uint8_t cut;                        /* the text was longer than kept */
    uint8_t bad;                        /* codewords that could not be put right (255: more) */
    uint8_t fixed;                      /* bits put right (255: more) */
};

struct pocsag_list {
    struct pocsag_entry e[POCSAG_LIST]; /* oldest first */
    int n;
    uint32_t next_id;
    uint16_t used;                      /* arena bytes in use */
    char arena[POCSAG_ARENA];
};

void pocsag_list_clear(struct pocsag_list *l);
/* a page in (@e's fields; len, off, id and cut set here), its text (@len
 * bytes, not NUL-ended) cut to POCSAG_TEXT; the oldest dropped until it
 * fits. Returns its index (always n - 1). */
int pocsag_list_add(struct pocsag_list *l, const struct pocsag_entry *e, const char *text, int len);
const char *pocsag_list_text(const struct pocsag_list *l, int i);  /* not NUL-ended: e[i].len */

/* 1 if a page to @ric passes the filter @want (0: every page) */
int pocsag_ric_ok(uint32_t want, uint32_t ric);
/* the filter typed: digits only, 1..POCSAG_RIC_MAX; "" is 0 (every page);
 * -1 if it is not a pager address */
int32_t pocsag_ric_parse(const char *s);

/* a text (@len bytes) as one line: control characters as spaces, runs
 * of them as one; into @out (@cap bytes, NUL-ended, cut to fit) */
void pocsag_flat(char *out, int cap, const char *text, int len);
/* the list's row: "HH:MM:SS  RIC  F BAUD text..." ("--:--:--" with no
 * clock); a tone-only page says TONE, a page with codewords that could not
 * be put right has "ERR!" before its text */
void pocsag_row(char *out, int cap, const struct pocsag_entry *e, const char *text);
/* "TONE", "NUM", "ALPHA" */
const char *pocsag_kind_name(int kind);

/* the reader: the text made fit for the screen, in place (a CR LF or a LF
 * as a line end, a CR alone as a line end, other control characters as
 * dots) */
void pocsag_reader_text(char *s);

/* the card's record into @out (@cap bytes): a head line (when, where,
 * RIC, function, kind, bit rate, the codewords put right or not), the
 * text, and an empty line, CR LF line ends. Returns the length; the text
 * is cut to fit. */
int pocsag_file_text(char *out, int cap, const struct pocsag_entry *e, const char *text);
/* 1: a file of @size bytes is to become POCSAG1.TXT before @add more are
 * appended (it would pass POCSAG_FILE_MAX; an empty one never) */
int pocsag_rotate_due(uint32_t size, uint32_t add);

/* the bit rates the page offers: 0 (all three side by side), 512, 1200,
 * 2400; and the frequency it offers besides the one it found: DAPNET's
 * amateur paging channel */
extern const uint16_t pocsag_bauds[];
#define POCSAG_BAUDS 4
#define POCSAG_DAPNET_HZ 439987500u

#endif
