/* The DMR ID database (ids.c): \IC-705\IDS.BIN on the card, OpenDMR's
 * "ODID" format (OpenDMR tools/ids/id_db.py build -o IDS.BIN, from
 * RadioID's user.csv): an ID's callsign, name and place. DMR and P25 IDs
 * are looked up in it.
 *
 * The card is the remote task's: ids_want() asks (from any task),
 * ids_poll() looks up in the remote task, ids_get() gives the answer. */
#ifndef IDS_H
#define IDS_H

#include <stdint.h>
#include "sd_paths.h"

struct ids_info {
    char callsign[16];
    char name[48];
    char city[40];
    char state[32];
    char country[32];
};


void ids_want(uint32_t id);             /* look @id up, soon */
/* 1: found, *out; 0: not in the database (or none on the card); -1: not
 * looked up yet */
int ids_get(uint32_t id, struct ids_info *out);
void ids_poll(void);                    /* the remote task: the lookups asked for */

/* after an answer: 1 the database is there and good, 0 there is none, -1
 * damaged or not readable (any task) */
int ids_state(void);

/* for "ids": the database's state */
void ids_report(void);

#endif
