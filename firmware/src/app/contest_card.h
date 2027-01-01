/* MENU > FIELD > CONTEST and the card (contest_card.c), between the
 * page (the GUI task) and the card (the remote task, its owner).
 *
 * The log is the journal CONTEST_FILE (sd_paths.h) in \SHACKBOX\LOGS, or
 * \IC-705 where the new folder could not be made (SDP_LOGS): a line
 * a change (contest.h), only ever appended, a line at a time as it is
 * made, so a pulled card or a power cut loses at most the line being
 * written. A line cut short is skipped when the log is read again, and
 * the next line written starts on a line of its own. NEW keeps the log
 * as CONTnnnn.TXT (renamed, not copied) and starts an empty one. The
 * exports (Cabrillo, ADIF) are made by the page a part at a time and
 * written beside the log here, replacing an older export of that name.
 *
 * RAM: the page's copy of the log (struct contest_book, about 38 kB) is
 * taken from the heap when the page opens (contest_card_open) and given
 * back when it closes; the journal is read into a block of its size
 * (at most CONTEST_FILE_MAX) for the reading only. The lines still to
 * be written (CONTEST_PEND) and the export's part (CONTEST_CHUNK) are in
 * .bss, so they reach the card after the page has closed.
 *
 * Every function but contest_card_poll is for the GUI task. Nothing here
 * keys or tunes. */
#ifndef CONTEST_CARD_H
#define CONTEST_CARD_H

#include <stdint.h>
#include "contest.h"

#define CONTEST_PEND     16             /* journal lines waiting for the card at most */
#define CONTEST_CHUNK    2048           /* an export's part */
#define CONTEST_FILE_MAX (64 * 1024)    /* a journal read at most: 500 contacts are about 35 kB */

enum {
    CC_CLOSED,                          /* the page is closed */
    CC_READING,                         /* the journal being read */
    CC_READY,                           /* the book is the page's (contest_card_book) */
    CC_NOMEM,                           /* no room for the book: the page does nothing */
    CC_TOOBIG,                          /* the journal is past CONTEST_FILE_MAX: NEW only */
};

struct contest_card_status {
    int state;                          /* CC_* */
    int no_card;                        /* no card when the journal was to be read */
    int bad_read;                       /* the journal there but not read (a card error) */
    struct contest_load load;           /* what the reading skipped */
    int pend;                           /* lines waiting */
    uint32_t written;                   /* lines written since the start */
    int error;                          /* the last card error (E_ code), 0 none since */
    int new_state;                      /* NEW: 0 none, 1 waiting, 2 done, -1 failed */
    int new_k;                          /* ... the old log's number (CONTnnnn.TXT), 0 nothing to keep */
    int export_busy;                    /* an export part waiting */
    int export_error;                   /* an export part not written: its E_ code */
    uint32_t seq;                       /* changes with every change above */
};

/* the book from the heap and the journal asked to be read: 0, or -1 no
 * room (state CC_NOMEM); contest_card_close gives it back */
int contest_card_open(void);
void contest_card_close(void);
/* the page's copy of the log, once read (CC_READY); 0 before */
struct contest_book *contest_card_book(void);
void contest_card_status(struct contest_card_status *s);

/* @n bytes of journal line @line (contest_line_*) to be appended, the
 * file stamped @date @time (YYYYMMDD, HHMMSS; 0 0: the card's default):
 * 0, or -1 not now (not CC_READY, NEW waiting, or CONTEST_PEND waiting) */
int contest_card_line(const char *line, int n, uint32_t date, uint32_t time);
/* NEW: once the lines waiting are written, the journal renamed
 * CONTnnnn.TXT (the first number free) and the next line starts a new
 * one: 0, -1 not now (not CC_READY/CC_TOOBIG, or already waiting) */
int contest_card_new(void);
/* an export's part: contest_card_export_space gives the place for it
 * (CONTEST_CHUNK bytes), or 0 while the last part is still waiting; once
 * filled, contest_card_export_put hands its @n bytes over as part of file
 * @name (8.3) beside the journal, @first: the file replaced. 0, or -1 */
char *contest_card_export_space(void);
int contest_card_export_put(const char *name, int n, int first);

/* the folder the log is in, for the screen ("\SHACKBOX\LOGS") */
void contest_card_dir(char *out, int size);

/* the remote task, as the card's owner (main.c card_poll) */
void contest_card_poll(void);

#endif
