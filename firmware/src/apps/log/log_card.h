/* LOG.BIN's card driver: reads the one logbook (BOOK\LOG.ADI) off the card
 * in the remote task (never the GUI, never all in memory) and keeps a
 * snapshot the page draws. Browse only here; edit, export and import are
 * their own steps. Nothing keys or tunes. */
#ifndef LOG_CARD_H
#define LOG_CARD_H

#include <stdint.h>
#include "log_browse.h"

#define LOG_VIS 10                      /* contacts shown at once */

enum log_state {
    LGB_IDLE,
    LGB_READING,                        /* a pass over the log is under way */
    LGB_READY,                          /* the page is filled */
    LGB_NOLOG,                          /* no BOOK\LOG.ADI on the card */
    LGB_NOMEM,                          /* no RAM lent for the id table */
    LGB_ERROR,                          /* a card error (snap.err says which) */
};

struct log_snap {
    int state;                          /* enum log_state */
    uint32_t total;                     /* winning, non-deleted contacts */
    uint32_t top;                       /* newest-first number of the top visible row */
    uint32_t n;                         /* rows in page[] (newest first) */
    struct log_row page[LOG_VIS];
    uint8_t truncated;                  /* more ids than the table held: counts may be low */
    char err[48];
};

void log_start(void);                   /* the card task: lend memory, read the newest page */
void log_poll(void);                    /* step a little each call */
int log_busy(void);                     /* 1 while a pass is under way */
void log_leaving(void);
void log_snap_get(struct log_snap *s);  /* copy the snapshot (any task) */
void log_scroll(int rows);              /* move the view by @rows (+ older, - newer) */
void log_rescan(void);                  /* read the log again */

#endif
