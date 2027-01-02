/* What lists are on the card (card_lists.c, #304): each one's entries,
 * size and date, for the LISTS page. Read only: nothing is written, fetched
 * or sent. The DMR call signs are not here: ids.h's ids_stored() knows them.
 *
 * The GUI task asks, looks at the state and takes the answer; the remote
 * task, the card's owner, reads (card_lists_poll, a few sectors a turn). */
#ifndef CARD_LISTS_H
#define CARD_LISTS_H

#include <stdint.h>

enum {
    CL_REPEATER,                        /* REPEATER.CSV: RPT DIR's */
    CL_DSTAR,                           /* RPT.CSV: DV MEMORY's and DR's */
    CL_REFLECT,                         /* REFLECT.CSV: the hotspot's reflectors */
    CL_DVDIR,                           /* DVDIR.BIN: the network directory (its entries not counted) */
    CL_SCANNER,                         /* SCANNER.CSV: the first scan list */
    CL_STATIONS,                        /* STATIONS.CSV: the hotspot map's */
    CL_N
};

enum { CLF_NONE, CLF_OK, CLF_ERROR };   /* not on the card, read, the card failed */

struct card_list {
    uint8_t state;                      /* CLF_* */
    uint8_t counted;                    /* entries is known */
    uint32_t entries;                   /* its lines but for a heading, '#' and empty ones */
    uint32_t size;                      /* bytes */
    uint32_t stamp;                     /* last written: FAT's date << 16 | time; 0 not known */
};

struct card_lists {
    struct card_list l[CL_N];
    int scan_more;                      /* scan lists beside SCANNER.CSV */
};

/* lines counted from a text that comes in parts */
struct cl_count {
    uint32_t entries;
    uint8_t any, skip, digit, first_done;
};
void cl_count_feed(struct cl_count *c, const uint8_t *t, uint32_t n);
void cl_count_end(struct cl_count *c);  /* the last line, if no newline ends it */

enum { CLS_IDLE, CLS_BUSY, CLS_DONE, CLS_NOMEM, CLS_NOCARD };

void card_lists_ask(void);              /* the card looked through; nothing if it already is */
int card_lists_state(void);             /* CLS_* */
int card_lists_take(struct card_lists *out);    /* 0 and the answer, once; -1 none */
void card_lists_cancel(void);           /* the page closes */
void card_lists_poll(void);             /* the remote task */

#endif
