/* The scanner's card side (scanner_file.c): its block from the heap while
 * it runs, the lists that are on read into it, and the heard log written
 * out of it. Receive only: nothing here keys or transmits.
 *
 * The lists (#293): \SHACKBOX\CONFIG\SCANNER.CSV, the first, and up to
 * eight more, \SHACKBOX\CONFIG\SCAN\NAME.CSV, of the same format. They
 * are the owner's files: reading them writes nothing into them. Which are
 * on, their groups and lockouts (struct scanner_keep) are in STATE.TXT
 * beside them, ShackBox's own, written whole as STATE.TMP and renamed.
 *
 * As chirp_file.h and fox_card.h: the GUI task takes the block
 * (scanner_file_open) and asks; the remote task, the card's owner
 * (scanner_file_poll from main.c's card_poll), reads the lists
 * into the block's list a sector at a time (never whole), and appends the
 * log lines the GUI task puts in the block's ring to SCANLOG.CSV
 * (scanner_log.h) every SCNR_FLUSH_MS or when the ring is half full. When
 * the scanner stops the GUI task gives the block up (scanner_file_close):
 * the remote task writes what is left and frees it. Nothing is in .bss but
 * pointers and states. */
#ifndef SCANNER_FILE_H
#define SCANNER_FILE_H

#include <stdint.h>
#include "scanner.h"
#include "sd_paths.h"                  /* SCAN_FILE */

#define SCNR_FILE_MAX  (64u * 1024u)    /* a bigger list is not read */
#define SCNR_LBA       64               /* clusters mapped: enough for SCNR_FILE_MAX at 1 KB a cluster */
#define SCNR_RING      1024             /* log lines on their way to the card */
#define SCNR_FLUSH_MS  5000
#define SCNR_RECENT    3                /* the last receptions, for the page */

/* the block's state */
enum { SCNR_F_IDLE, SCNR_F_LOADING, SCNR_F_LOADED, SCNR_F_CLOSING };
/* what the read found: a list, at least; else why there is none */
enum { SCNR_R_FILE, SCNR_R_NOFILE, SCNR_R_NOCARD, SCNR_R_BIG, SCNR_R_ERROR };

struct scanner_mem {
    struct scanner_list list;           /* the lists that are on, a part each: its id the list's number in keep */
    struct scanner_keep keep, found;    /* the lists there are, once loaded; (found: while it looks) */
    uint8_t dirty;                      /* keep is newer than the card's: STATE.TXT not read */
    uint8_t no_lists;                   /* only which there are: none read (MEMORY, a band) */
    int8_t bad_list;                    /* a list that is on and was not read, and why; -1 none */
    uint8_t bad_why;                    /* ... SCNR_R_* */
    struct scanner sc;
    struct scanner_rd rd;
    struct scanner_heard recent[SCNR_RECENT];  /* newest first */
    int n_recent;
    uint32_t sync0, voice0;             /* the decoder's counters as the reception began (scanner_ui.c) */
    int result;                         /* SCNR_R_*, once loaded */
    uint32_t lost_ring;                 /* lines the ring had no room for (the GUI task's) */
    uint32_t lost_card;                 /* lines the card did not take (the remote task's) */
    uint32_t written;                   /* lines on the card */
    volatile uint32_t head, tail;       /* the ring: head the GUI task's, tail the remote's */
    uint32_t last_ms;                   /* the last write */
    uint32_t lba[SCNR_LBA];
    uint8_t sector[512] __attribute__((aligned(4)));
    char ring[SCNR_RING];
};

/* the GUI task: the block, and the lists asked for; 0 if the heap has
 * not the room (*@wait 0) or the last block is still being written out
 * (*@wait 1: try again soon). @k: the lists as known (scanner_keep_first
 * before any were read); @dirty: changed since the card's were; @lists 0:
 * only which there are */
struct scanner_mem *scanner_file_open(int *wait, const struct scanner_keep *k, int dirty, int lists);
int scanner_file_state(void);           /* SCNR_F_* */
/* a log line (scanner_log_line), counted lost if the ring is full */
void scanner_file_line(struct scanner_mem *m, const char *t, int n);
/* the scanner stopped: the rest written, then the block freed */
void scanner_file_close(struct scanner_mem *m);
const char *scanner_file_path(void);    /* where the first list is (sdp_file_path), for the screen */

/* ADD: a channel put at the end of a list, the file made if there is
 * none (csv_edit.h: the one before kept as NAME.OLD). The line is read
 * back as the scanner would read it before anything is written, so one it
 * would skip is never added.
 *
 * NEW: NAME.CSV with its header line alone, written whole as NAME.TMP and
 * renamed. RENAME: the file's name alone. DELETE: the list becomes
 * NAME.OLD, so it can still be had back on a PC. Not the first list's.
 * One of them at a time. */
enum { SCNR_A_IDLE, SCNR_A_BUSY, SCNR_A_DONE,
       SCNR_A_THERE,                    /* the frequency is in the list, or a list has the name, already: nothing written */
       SCNR_A_FULL,                     /* the list is full, or as long as it may be */
       SCNR_A_FAILED };                 /* no card, or it said no: the list as it was */
/* the GUI task: 0 asked, -1 not now (one under way, or no room) */
int scanner_file_add(const char *list, uint32_t hz, int mode, const char *name, const char *group);
int scanner_file_new(const char *list);
int scanner_file_rename(const char *list, const char *to);
int scanner_file_delete(const char *list);
int scanner_file_added(void);           /* SCNR_A_*; an answer is given once */

/* STATE.TXT: @k written: 0 asked, -1 not now; how it went, once, as
 * scanner_file_added (DONE or FAILED) */
int scanner_file_keep(const struct scanner_keep *k);
int scanner_file_kept(void);

/* the remote task, between transfers */
void scanner_file_poll(uint32_t now_ms);

#endif
