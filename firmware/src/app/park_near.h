/* The nearest parks, summits or WWFF areas from a list on the card
 * (park_near.c, #147): your own CSV file, read once from end to end, in any
 * order and with the columns in any order. The first line that names a
 * reference, a latitude and a longitude column is the heading, so the lists
 * the programs give out work as they come:
 *
 *   reference (or SummitCode), name (or SummitName), latitude, longitude;
 *   active or status: 0, "deleted", "inactive" or "national" lines left out
 *
 * Lines before it, and lines that do not make sense, are left out. Fields
 * may be in quotes. Pure: no card, no heap. */
#ifndef PARK_NEAR_H
#define PARK_NEAR_H

#include <stdint.h>
#include "pota.h"

#define PARK_NEAR_N    8                /* the nearest kept */
#define PARK_NEAR_LINE 512              /* a line's characters looked at (the rest left) */
#define PARK_NEAR_NAME 40

struct park_near_row {
    char ref[POTA_REF_MAX + 1];
    char name[PARK_NEAR_NAME + 1];
    uint32_t m;                         /* metres away */
    int point;                          /* 0 N, 1 NE .. 7 NW */
};

struct park_near {
    int prog;                           /* POTA_PROG_* */
    int32_t lat, lon;                   /* here, degrees x 10^6 */
    int col_ref, col_name, col_lat, col_lon, col_live;     /* -1 not there */
    int heading;                        /* the heading line was found */
    uint32_t rows;                      /* places with a position */
    int n;
    struct park_near_row best[PARK_NEAR_N];     /* nearest first */
    char line[PARK_NEAR_LINE];
    int len;
};

void park_near_start(struct park_near *p, int prog, int32_t lat_e6, int32_t lon_e6);
void park_near_feed(struct park_near *p, const char *text, int n);
void park_near_end(struct park_near *p);        /* the last line, if it has no end */

#endif
