/* SET > SD Card and SET > System Check > BUG REPORT (bug_card.c): the one-file bug report
 * (bug_report.h) written to \SHACKBOX\BUGS\BUGRPT.TXT (sd_paths.h
 * SDP_D_BUGS, SDP_BUG_FILE; the folder made when missing), replacing the
 * last one. The page asks (the gui task); the remote task, the card's owner,
 * builds it in its turn into a block from the heap, given back once
 * written. Only that one file is written; nothing is read from the card. */
#ifndef BUG_CARD_H
#define BUG_CARD_H

enum { BUG_IDLE, BUG_BUSY, BUG_DONE, BUG_FAILED };

#define BUG_FILE_MAX (12 * 1024)        /* the report's bytes at most */
#define BUG_LOG_BYTES (8 * 1024)        /* the log's last bytes looked at */

void bug_card_ask(void);                /* the gui task */
int bug_card_state(int *result);        /* BUG_*; *@result the last one's 0 or E_ code */
void bug_card_poll(void);               /* the remote task */

#endif
