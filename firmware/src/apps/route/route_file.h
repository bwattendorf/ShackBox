/* The route file and the repeater list read from the card for the ROUTE
 * app (route_file.c, docs/MANUAL.md): the user's own track (ROUTE.GPX) or
 * waypoint list (ROUTE.TXT) in \SHACKBOX\CONFIG, then REPEATER.CSV (the
 * repeater directory's list, docs/REPEATERS.md), both fed to the route
 * library (shackbox_route.h) which keeps the repeaters near the route in
 * travel order.
 *
 * As rptdir_file.h: the gui task asks (route_file_ask), the remote task,
 * the card's owner, does the reading at its turns (route_file_poll), and
 * the gui task takes the answer once route_file_state() is no longer
 * RT_BUSY (route_file_take). The job's memory (the route library's work
 * area, about 21 KB, plus the answer and, while the route file is parsed,
 * a buffer for it) comes from the heap when asked and is given back when
 * the answer is taken or the page closes. The files are only read.
 * Nothing here tunes or transmits. */
#ifndef ROUTE_FILE_H
#define ROUTE_FILE_H

#include <stdint.h>
#include "shackbox_route.h"

#define ROUTE_UI_MAX    SBX_ROUTE_MAX           /* the most kept and shown */
#define ROUTE_LINE      256                     /* a CSV line longer than this is cut (counted bad) */
#define ROUTE_FILE_MAX  (256u * 1024u)          /* a route file bigger than this is refused */
#define ROUTE_CSV_MAX   (4u * 1024u * 1024u)    /* a REPEATER.CSV bigger than this is not read */
#define ROUTE_SECTORS   16                      /* CSV sectors read a turn (8 KB) */

/* the ranges the page steps through: the farthest a repeater may be from
 * the route to be kept, km (0 any) */
#define ROUTE_RANGES { 5, 10, 25, 50, 0 }
#define ROUTE_N_RANGES 5

enum {
    RT_IDLE,                            /* nothing asked, or the answer taken */
    RT_BUSY,                            /* asked; the remote task's turns */
    RT_DONE,                            /* read: the answer waits (route_file_take) */
    RT_NOROUTE,                         /* no ROUTE.GPX and no ROUTE.TXT */
    RT_EMPTY,                           /* the route file is empty, or has no point */
    RT_BIG,                             /* the route file is past ROUTE_FILE_MAX */
    RT_NOCARD,                          /* no card, or not ours */
    RT_NOMEM,                           /* no heap for the job */
    RT_ERROR,                           /* the card said no */
};

enum { ROUTE_FROM_NONE, ROUTE_FROM_GPX, ROUTE_FROM_WPT };

struct route_answer {
    int kind;                           /* RT_DONE, or why there is nothing */
    int from;                           /* ROUTE_FROM_* the file read */
    int points;                         /* route points read */
    uint64_t len_m;                     /* the route's length */
    int n;                              /* repeaters kept, in travel order */
    struct sbx_route_rpt r[ROUTE_UI_MAX];
    int lines, errors, matched;         /* the library's CSV counts */
    uint32_t csv_bytes;                 /* REPEATER.CSV size */
};

/* the gui task: 0 asked, -1 a job is already under way (ask again later).
 * @max_m: keep repeaters within this many metres of the route (0 any) */
int route_file_ask(uint32_t max_m);
int route_file_state(void);
/* once the state is RT_DONE: the answer into @out, the job's memory given
 * back, the state RT_IDLE; -1 if there is none */
int route_file_take(struct route_answer *out);
/* the page closed: a job under way stopped at its next turn, an answer
 * not taken given back */
void route_file_cancel(void);

/* the remote task, between transfers */
void route_file_poll(void);

#endif
