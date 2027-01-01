/* MPAD, the memo pad (mpad.c): the last MPAD_N frequencies and modes
 * written with MENU > RADIO > MPAD's WRITE, newest first; a new one pushes the
 * oldest out. Kept in \SHACKBOX\CONFIG\MPAD.CSV on the card (moved there
 * once from \IC-705 at start; sd_paths.h SDF_MPAD), a text file as
 * MEMORY.CSV (memory.h), newest first:
 *
 *   # comments, and the header line, are skipped
 *   FREQUENCY,MODE
 *   7.074000,USB
 *   146.520000,FM
 *
 * The frequency in MHz (or in Hz, without a '.'), the mode as the radio
 * shows it. A line that is not right is skipped (and said in the log);
 * past MPAD_N lines, the rest are dropped.
 *
 * The GUI task reads and changes the memos; the remote task, the card's
 * owner, loads the file at start-up and writes it a while after a change. */
#ifndef MPAD_H
#define MPAD_H

#include <stdint.h>
#include "sd_paths.h"

#define MPAD_N    10

struct mpad_memo {
    uint32_t hz;                        /* 0: none */
    int8_t mode;                        /* RADIO_* */
};

/* the GUI task */
int mpad_count(void);
int mpad_get(int i, struct mpad_memo *out);     /* 0 the newest: 1, or 0 past the end */
/* @hz, @mode on top, the oldest out if full: 1; 0 if the newest is the same already */
int mpad_write(uint32_t hz, int mode);
void mpad_clear(void);
uint32_t mpad_seq(void);                /* changes with the memos */

/* the list itself, @n of MPAD_N in @list: @m on top, newest first; the new count */
int mpad_push(struct mpad_memo *list, int n, const struct mpad_memo *m);
/* the text: @list (MPAD_N) from @text, newest first; the memos found. @bad,
 * if not 0, counts the lines skipped. */
int mpad_parse(const char *text, struct mpad_memo *list, int *bad);
/* @n memos of @list as the file's text into @out (@size bytes): its
 * length, or -1 if it did not fit */
int mpad_format(char *out, int size, const struct mpad_memo *list, int n);

/* the remote task */
void mpad_load(void);                   /* once the card is open */
void mpad_poll(void);                   /* a change left alone a while: to the card */
void mpad_flush(void);                  /* a change to the card now (switching off) */

#endif
