/* The DMR ID database (ids.c): IDS.BIN in \SHACKBOX\CONFIG on the card, or
 * in \IC-705 as before, OpenDMR's "ODID" format: an ID's callsign, name and
 * place. DMR and P25 IDs are looked up in it. Made from RadioID's user.csv
 * by the radio (ids_make.h), by tools/ids_make.py or by OpenDMR's id_db.py.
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

/* the file is looked for (any task; the remote task does it at its turn):
 * then ids_stored() says what is there */
void ids_look(void);
/* 1: a good database: its records and its date (FAT's, date << 16 | time);
 * 0 none (or not looked for yet), -1 damaged or not readable (any task) */
int ids_stored(uint32_t *records, uint32_t *stamp);
/* the remote task: another file took its name (ids_make.c): opened again,
 * and the answers given from the old one asked again */
void ids_reload(void);

/* for "ids": the database's state */
void ids_report(void);

#endif
