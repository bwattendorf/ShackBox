/* RPT.CSV read from the card (rpt_file.c) for MENU > DV > DV MEMORY: the GUI
 * task asks (rpt_file_request), the remote task, the card's owner, reads
 * and parses it at its next turn (rpt_file_poll), and the GUI task takes
 * the list once rpt_file_state() is no longer RPT_F_READING. The file is
 * only read, never written. */
#ifndef RPT_FILE_H
#define RPT_FILE_H

#include "rpt.h"

enum {
    RPT_F_NONE,                         /* not asked yet */
    RPT_F_READING,                      /* asked; the remote task's turn */
    RPT_F_OK,                           /* the list holds a repeater or more */
    RPT_F_NOFILE,                       /* no RPT.CSV in \IC-705 */
    RPT_F_EMPTY,                        /* a file without a good line */
    RPT_F_BIG,                          /* past RPT_FILE_MAX, or not read */
    RPT_F_NOCARD,                       /* no card, or no \IC-705 */
    RPT_F_NOMEM,                        /* no heap for the list or the text */
};

/* the GUI task */
void rpt_file_request(void);
int rpt_file_state(void);
/* once the state is RPT_F_OK: the list and its counts (the GUI task
 * reads them only while no new request is under way) */
const struct rpt *rpt_file_list(int *n);
const struct rpt_count *rpt_file_count(void);

/* the remote task */
void rpt_file_poll(void);

#endif
