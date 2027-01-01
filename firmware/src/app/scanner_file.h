/* The scanner's card side (scanner_file.c): its block from the heap while
 * it runs, SCANNER.CSV read into it, and the heard log written out of it.
 * Receive only: nothing here keys or transmits.
 *
 * As chirp_file.h and fox_card.h: the GUI task takes the block
 * (scanner_file_open) and asks; the remote task, the card's owner
 * (scanner_file_poll from main.c's card_poll), reads \SHACKBOX\CONFIG\SCANNER.CSV
 * into the block's list a sector at a time (never whole), and appends the
 * log lines the GUI task puts in the block's ring to SCANLOG.CSV
 * (scanner_log.h) every SCNR_FLUSH_MS or when the ring is half full. When
 * the scanner stops the GUI task gives the block up (scanner_file_close):
 * the remote task writes what is left and frees it. Nothing is in .bss but
 * a pointer and the state. */
#ifndef SCANNER_FILE_H
#define SCANNER_FILE_H

#include <stdint.h>
#include "scanner.h"
#include "sd_paths.h"                  /* SCAN_FILE */

#define SCNR_FILE_MAX  (64u * 1024u)    /* a bigger SCANNER.CSV is not read */
#define SCNR_LBA       64               /* clusters mapped: enough for SCNR_FILE_MAX at 1 KB a cluster */
#define SCNR_RING      1024             /* log lines on their way to the card */
#define SCNR_FLUSH_MS  5000
#define SCNR_RECENT    3                /* the last receptions, for the page */

/* the block's state */
enum { SCNR_F_IDLE, SCNR_F_LOADING, SCNR_F_LOADED, SCNR_F_CLOSING };
/* what the read found */
enum { SCNR_R_FILE, SCNR_R_NOFILE, SCNR_R_NOCARD, SCNR_R_BIG, SCNR_R_ERROR };

struct scanner_mem {
    struct scanner_list list;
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

/* the GUI task: the block, and SCANNER.CSV asked for; 0 if the heap has
 * not the room (*@wait 0) or the last block is still being written out
 * (*@wait 1: try again soon) */
struct scanner_mem *scanner_file_open(int *wait);
int scanner_file_state(void);           /* SCNR_F_* */
/* a log line (scanner_log_line), counted lost if the ring is full */
void scanner_file_line(struct scanner_mem *m, const char *t, int n);
/* the scanner stopped: the rest written, then the block freed */
void scanner_file_close(struct scanner_mem *m);
const char *scanner_file_path(void);    /* where it is (sdp_file_path), for the screen */

/* ADD: a channel put at the end of SCANNER.CSV, the file made if there is
 * none (csv_edit.h: the one before kept as SCANNER.OLD). The line is read
 * back as the scanner would read it before anything is written, so one it
 * would skip is never added. */
enum { SCNR_A_IDLE, SCNR_A_BUSY, SCNR_A_DONE,
       SCNR_A_THERE,                    /* the frequency is in the list already: nothing written */
       SCNR_A_FULL,                     /* the list is full, or as long as it may be */
       SCNR_A_FAILED };                 /* no card, or it said no: the list as it was */
/* the GUI task: 0 asked, -1 not now (one under way, or no room) */
int scanner_file_add(uint32_t hz, int mode, const char *name, const char *group);
int scanner_file_added(void);           /* SCNR_A_*; an answer is given once */

/* the remote task, between transfers */
void scanner_file_poll(uint32_t now_ms);

#endif
