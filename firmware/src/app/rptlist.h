/* The repeater in use into the user's own list, REPEATER.CSV (#263), and
 * one of that list back to the radio's shift and tone (rptlist.c). The
 * list's format: docs/REPEATERS.md; its columns may be in any order, and
 * what this does not know (other columns, comments) stays as it is.
 *
 * LOOK reads the whole list for one on the same frequency; WRITE changes
 * that line, or adds one at the end, by csv_edit.h: the list before it is
 * kept as REPEATER.OLD, and a power cut leaves one of the two whole. The
 * page asks between the two (memory_ui.c), so none is doubled unasked.
 * The GUI task asks; the remote task, the card's owner, does it.
 * Settings and a file only: nothing here tunes or transmits. */
#ifndef RPTLIST_H
#define RPTLIST_H

#include <stdint.h>
#include "memory.h"
#include "shackbox_rptdir.h"

#define RPTL_NAME 24                     /* the library's NAME_LEN */

struct rpt_save {
    struct mem_ch c;                    /* the radio's now (mem_extra_capture) */
    char name[RPTL_NAME + 1];            /* "": a line changed keeps its own */
    int pos;                            /* 1: @lat_e7 and @lon_e7 go with it */
    int32_t lat_e7, lon_e7;
};

enum { RPTL_IDLE, RPTL_BUSY, RPTL_LOOKED, RPTL_SAVED,
       RPTL_COLUMN,                    /* the list lacks a column this one needs: rptlist_column() */
       RPTL_BIG, RPTL_NOCARD, RPTL_NOMEM, RPTL_ERROR };

struct rpt_found {
    uint32_t line;                      /* of the list, from 1; 0: none on this frequency */
    int same;                           /* its shift, tone and mode are these too */
    char name[RPTL_NAME + 1], call[12];
    char text[48];                      /* "146.940 -0.600 100.0 FM" */
};

/* 1: @mode is one the list has a name for (FM and the digital voice modes) */
int rpt_mode_ok(int mode);
/* a look for @s's frequency; 0, or -1 while one is under way */
int rptlist_look(const struct rpt_save *s);
/* @s over line @line (a look's), or with 0 after the last; 0 or -1 */
int rptlist_write(const struct rpt_save *s, uint32_t line);
int rptlist_state(void);               /* RPTL_* */
const struct rpt_found *rptlist_found(void);   /* after RPTL_LOOKED */
const char *rptlist_column(void);      /* "Offset" .., after RPTL_COLUMN */
void rptlist_done(void);               /* the outcome seen */
void rptlist_poll(void);               /* the remote task, each turn */

/* one of the list as a memory channel: rptdir_mem_of's, and its shift,
 * tone or code, and FM-N. 0; 1: its tone or code is not one this radio
 * has, left out; -1 no frequency */
int rpt_mem_of(const struct sbx_rpt *r, struct mem_ch *c);

#endif
