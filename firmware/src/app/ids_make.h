/* IDS.BIN (ids.h) made on the radio from the list of DMR IDs the operator
 * downloaded and copied to the card: \SHACKBOX\CONFIG\USER.CSV (or \IC-705),
 * RadioID.net's user.csv as it is (ids_csv.h). Only when asked; nothing is
 * fetched (docs/SERVICES.md), nothing is sent, no call or name is logged.
 *
 * The list is tens of megabytes, the RAM is not: it is read four times, a
 * few milliseconds a turn of the remote task, the card's owner.
 *   1 checked and measured: the columns, the order, how long each part is
 *   2 the records, 3 the first names, 4 the places: written to IDSNEW.TMP
 * then IDSNEW.TMP is read back and checked, and takes IDS.BIN's name. A
 * name or place seen lately is stored once; what is stored once and what is
 * not is decided the same way in each reading, so nothing of it is kept.
 * A list not in the order of its IDs is sorted first: runs as long as the
 * RAM holds, merged 16 at a time (IDSORTA.TMP, IDSORTB.TMP).
 *
 * The old IDS.BIN answers until the new one is whole and checked. A power
 * cut anywhere leaves one whole IDS.BIN: between the two renames (old to
 * IDSOLD.TMP, new to IDS.BIN) the next start finishes them.
 * The new file has the list's date. */
#ifndef IDS_MAKE_H
#define IDS_MAKE_H

#include <stdint.h>

enum { IDM_IDLE, IDM_BUSY, IDM_DONE, IDM_FAILED, IDM_STOPPED };
/* why it failed */
enum {
    IDW_NOCARD = 1,
    IDW_NOFILE,                         /* no USER.CSV */
    IDW_COLUMNS,                        /* not such a list: no RADIO_ID and CALLSIGN in its first line */
    IDW_EMPTY,                          /* no record in it, or fewer than what is not one */
    IDW_MEMORY,
    IDW_FULL,                           /* the card is full */
    IDW_CARD,                           /* the card failed, or kept something else than was written */
    IDW_CHANGED,                        /* the list changed while it was read */
    IDW_BIG,                            /* more than IDS.BIN's format or its reader take */
};

struct ids_make_status {
    int state, why;
    int pct;                            /* 0 to 100, never back */
    uint32_t records;                   /* in the new IDS.BIN */
    uint32_t skipped;                   /* lines that are no record, and IDs that came again */
    uint32_t unplaced;                  /* records whose place had no room (a strange list) */
    int sorted;                         /* the list had to be sorted */
};

/* any task */
void ids_make_start(void);
void ids_make_stop(void);               /* IDS.BIN as it was */
void ids_make_get(struct ids_make_status *s);
/* the remote task's turn; the first one mends what a power cut left */
void ids_make_poll(void);

#endif
